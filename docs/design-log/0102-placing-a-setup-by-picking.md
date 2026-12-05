# DL-0102: Placing a setup on its machine by picking, in the main window

- **Status:** implemented
- **Module:** libs/document (`MountPoint`, `SetupPlacement::mountPoint`, `mountBox`, `seat`,
  `withPlacedWorkholding`, `placementTurn`, `seatAngles`, `projectOnMachine`, `Document::addSetup`),
  libs/cad (`facesAround`), apps/opencam-gui (`SetupPlacementPanel`, `MainWindow`)
- **Patent gate:** low (citation only). The shortest rotation between two directions.
- **Author(s):** OxCAM contributors

## Problem

Placing a setup's work on its machine (DL-0037) took a window of its own with a choice of how a
click snaps (a face's centre, where a rotary axis meets it, the point clicked), the axis carrying
the work, the machine point in machine coordinates, and a work point set by buttons or a click.
The work was never turned by what it was put on: a vise put on a 4th axis's faceplate stood as on
the table, and only a click with the work placed by its workholding turned the workholding's up
(DL-0100), which a kept workholding (DL-0101) cannot do. Users had to type rotations, and read
numbers that mean nothing to them. A second setup also started on the default machine with box
stock, when it almost always carries on from the setup before it.

## Approach

**In the main window.** Place on machine replaces the properties with `SetupPlacementPanel` and
shows the machine at machine zero in the main view, with the work where the placement puts it,
until Done (the placement committed as one undo step) or Cancel. Meanwhile the project tree, the
edit actions and undo are disabled, and the view does not follow the project. Simulating, opening
a project, or the setup going away cancels it.

**A click mounts the work.** What was clicked on the machine says where the work goes and how it
sits; there is no snap mode, no carrier choice and no machine point to read or type:

- a flat face: its centre, or where the rotary axis that turns it meets it when the face is
  square to that axis (a rotary table's top, a faceplate); the work is seated on the face;
- a circle or an arc: its centre, seated on its plane (the flat face it bounds, else the plane
  across its axis, facing out of the machine part clicked);
- a round face: the point of its axis, seated across the axis, facing out of the part;
- a corner or a straight edge: that point, seated on the flat face it lies on (of several, the one
  nearest the way the work's up points now); not on a flat face, just moved there.

Parts imported from STL have only a mesh: there a click finds the flat face under it (its
centre, or where the rotary axis meets it, seated on it) or a cylinder's wall (the point of its
axis, seated across it); a mesh has no edges or corners to pick.

The axis carrying the part clicked carries the work (`carrier`), as before; the panel says it.

**Seated.** The work's up (`workUp`) is its workholding's: the template's own up
(`WorkholdingTemplate::up`, not its model's Z: a vise drawn Y-up stands on its jaw tops' side),
posed (DL-0100, DL-0101); else the WCS Z (the stock's bottom on the face). Seating stores `seat`, the shortest rotation taking the
up, as the typed rotation leaves it, onto the face's outward normal, as turns about machine X,
then Y, then Z. The work's turn is `seat * rotation`, so the typed rotation is relative to the
seat: a turn about the up spins the work on the face. Files without `seat` turn as before.

**Offset and rotation, typed or dragged.** Each has an axis to a line. A handle at the mounted
point, along the work's axes as mounted (OCCT's `AIS_Manipulator`, its size fixed on screen),
moves the work along its arrows and turns it about its rings; the handle moves nothing itself:
the view reports the drag since it started (`Scene::handleMove`) and `movedPlacement` makes the
offset (the mounted point moved) and the rotation (the drag's turn taken back through the seat,
so it stays relative to it). A drag's turn snaps to 10 degree steps (1 degree with Shift held)
about the handle's centre; the values are rounded to whole degrees and 0.1 mm (0.01 in).

**Undo while placing.** The placement is committed as one undo step on Done; until then Edit >
Undo and Redo (Ctrl+Z, Ctrl+Y) step through the panel's own changes: each click, field, mounting
point choice or drag (one step, once let go).

**The mounting point.** A list (`SetupPlacement::mountPoint`): the WCS origin; the workholding's
mount datum (`on_workholding` before, still read); a point picked on the work (`workPoint`); or a
point of the box, along the WCS axes, of the workholding and fixtures, the stock or the part
(`mountBox`: min, centre or max per axis; bottom centre by default). Points worked out from the
work are resolved where the work is placed (`withPlacedWorkholding`), so they follow the stock
and the workholding.

The mounting point is chosen as the WCS origin is (DL-0101's setup properties): a picked point
by a Pick button and a click on a circular edge, a face or a corner of the work; a box point by
its level (top, middle, bottom) and a 3 x 3 grid seen from above, or a click on the box drawn
around the work, its 27 points shown as markers. While a point is being picked the machine is
hidden, so it neither hides the work nor takes the click; the pick brings it back.

**New setups.** A setup added after another starts on that setup's machine, with its stock from
what that setup left (`StockKind::FromSetup`).

## Sources

- R. M. Murray, Z. Li, S. S. Sastry, *A Mathematical Introduction to Robotic Manipulation*, CRC
  Press, 1994, chapter 2 (rotations, the exponential coordinates of a rotation).

## Deviations from sources

None.

## Correctness and tests

- `tests/unit/document/PlacementTest.cpp` (tag `[placement]`): seating takes the up onto the
  normal for several normals (including the up itself and its opposite), and a typed spin keeps it
  there; the vise of `vise_project` mounted on a 4th axis's faceplate by the bottom centre of its
  box stands out of the faceplate along +X, centred on the A axis, nothing behind the face, and by
  the stock's box the stock does.
- `tests/unit/document/WorkholdingTest.cpp` (`[wizard]`): the vise drawn Y-up, posed, has its
  template's up along the WCS Z and its model's Z elsewhere.
- `tests/unit/document/ProjectTest.cpp`: the mount point, its box and the seat round-trip;
  `on_workholding` of older files reads as the workholding's mount datum.
- GUI (`gui.setup_placement_pick`): a face of the plate picked on the work, then the round
  table's top: carried by C, the WCS where the C axis meets the top.
- `PlacementTest` (`[placement]`): a dragged placement puts the work exactly where the drag
  does (moves, turns about the work's up and about any axis), a turn about the up changes only
  the typed Z; the angles round-trip.
- GUI (`gui.setup_placement_drag`): mounted on the round table, the handle shows; dragged 33
  degrees about the up (snapped to 30) and 10 mm along X, the rotation and the offset take it.
- GUI (`gui.setup_placement_mouse_ring`, `_arrow`): a ring and an arrow of the handle found
  under the mouse and dragged twice, as a user does: the work turns (or moves) and the handle is
  there again. One handle is kept and only moved: OCCT crashes dragging a manipulator detached
  from its object, which a handle made again under the cursor was.
- GUI (`gui.setup_placement_undo`): after a drag, Edit > Undo takes it back and Redo does it
  again.
- GUI (`gui.setup_placement_box`): the stock box chosen hides the machine and draws 27 points; a
  click on the top front right one chooses it and brings the machine back.

No toolpath changes: `kToolpathRevision` stays.

## Known limitations

- Machine parts imported from STL are meshes: no circle or edge of them can be picked. Import
  the machine's STEP to pick on its exact geometry.
- A corner where several flat faces meet seats on the one nearest the work's current up, not the
  one under the cursor.
- The click on a machine face no longer turns a workholding's up (DL-0100); a workholding that
  faces along another WCS axis is set up so in its own dialog, and the placement seats it.
