# DL-0103: A change of the WCS keeps the work where it is

- **Status:** implemented
- **Module:** libs/document (`keepWorkInPlace`, `keepPlacementsInPlace`, `setOrientation`,
  `Document::modify`, `commands::applyChange`), apps/opencam-gui (setup page's part orientation)
- **Patent gate:** low (citation only). A change of basis by a signed permutation.
- **Author(s):** OxCAM contributors

## Problem

Issue #70. A setup's workholding and its box, cylinder, tube and hex stock are given along the
WCS axes: `SetupWorkholding::up` is one of the WCS axes and `rotation` turns about it (DL-0100);
box stock lies along the WCS axes, a bar along a WCS `axis` with its `flats` facing another, with
sizes, sides and offsets per WCS axis (DL-0038, DL-0098). When the WCS turned, these values stayed
the same and so meant other directions around the part: the vise and the stock jumped. A user who
clamped the part ("jaws close along WCS Y") and then set the WCS lost the clamping. Only a WCS pick
on the workholding itself turned the vise back (`setOrientation`'s `onWorkholding`), and only by
quarter turns about Z. A placement on the machine by the WCS origin, or by a point of a box along
the WCS axes (DL-0102), moved the work on the machine when the origin or the axes changed.

The rule: **a change of the WCS never moves anything physical.** The part, the stock, the
workholding and the placement on the machine stay where they are; only their coordinates change.

## Options

1. **Re-express the WCS-relative values on every change of the WCS.** The values keep their
   meaning (along WCS axes, as the editors show them) and are rewritten for the new axes.
2. **Keep the pose in the part (project) frame.** The workholding's up and turn, and the stock's
   directions, are stored in the project frame; the WCS is a coordinate system on top, and the
   editors convert to and from "along WCS Y" when they show and set them.

Option 2 removes the class of bug for good and could hold a pose that no WCS axis expresses. But
everything that places stock and workholding is written along the WCS axes: `resolveStock` sizes
stock from the part's box along them and puts the rounding at WCS +Z, `stockAroundPart` and the
setup page's sides and offsets are per WCS axis, `poseWorkholding` closes the jaws on the stock's
box in the holding frame, and the GUI, the agent commands (ADR-0010) and the project file all speak
WCS axes. Moving all of that into the project frame is a new file format with a migration, a
rewrite of the stock and workholding resolution, and editors that convert both ways, for a
benefit that only shows when the WCS is not square to the stock, which a box along the WCS cannot
be in either option.

**Chosen: option 1**, done once, in `Document::modify`, so it covers every way the WCS changes
(a pick on the part, a fixture or the workholding, a flip, a change of mode, Default, axes typed
through the agent commands) without each editor remembering it.

## Approach

**When.** `Document::modify` runs `keepWorkInPlace(doc, before, next)` right after the change,
before the linked workholdings and the WCS origins are kept, and `keepPlacementsInPlace` after the
origins are kept (it needs the new origin). Both compare each setup with what it was before the
change. A value the change set itself (the stock, the workholding or the placement edited in the
same change) is taken as given in the new WCS. The panels' edits go through the commands
(`commands::applyChange`, ADR-0010), which check that the commands made exactly the panel's
change: what the document keeps itself is part of the expected result there, as the WCS origins
already were (the stock and workholding by `keepWorkInPlace` on the panel's change, the placement
as the document kept it), and a refusal reaches the panel as the document's own message. Undo, redo and reading a file do not go through
`modify`, so they restore and read values as they are: old project files open unchanged.

**Square changes.** When the new axes are the old ones in another order or sense (the matrix
`A_new^T A_old` has one ±1 in each row and column), old axis j is new axis i with sign s:

- the workholding's up is `A_new^T A_old up`, again a WCS axis; its rotation is the quarter turn
  (0, 90, 180 or 270) that puts the holding frame's X (`holdingFrame(up)` turned by `rotation`)
  on the same direction in the project. A lathe's workholding stands on WCS Z whatever `up` says,
  so only its rotation is re-expressed;
- the stock's box sizes and per-axis positions move to the axis they are now on; on an axis whose
  sense flipped, a Min side becomes a Max side and a centre offset changes sign; a bar's `axis` and
  hex `flats` move the same way, and its top and bottom offsets (its + and − ends) swap when its
  axis flips; box stock's top and bottom offsets swap when Z flips.

Stock sized from the part has offsets that the new axes may put elsewhere: box stock has one
offset at the four sides, others at the top and bottom, and rounding adds to WCS +Z (a bar along
Z: its + end). After re-expressing, the stock is resolved again and compared with what it was
(every corner, or a bar's ends and diameter, to 1e-6 mm). If it is not the same solid, it becomes
**fixed stock where it was**: its size along the new axes, placed by a centre offset from the
part's box. The solid does not move; it no longer resizes with the part, which the setup page
shows by its size choice.

**Changes that are not square.** A box along the new axes cannot be the old box, and a workholding
standing on a WCS axis cannot stand on the same direction. When the setup has a workholding of its
own or fixed stock, the change is refused with a message naming the setup and saying what would
move and what to do (pick axes along or across the current ones, take the workholding off first,
or size the stock from the part). Stock sized from the part is fitted to the part along the new
axes, as it always was: it is defined as the part's box along the WCS, so there is no "where it
was" for it to keep, and refusing would block the first thing a new setup does, choosing its WCS.

**What does not move with the origin.** The stock is placed on the part's box along the WCS axes,
and the workholding around the stock, neither from the WCS origin, so a new origin (a new Origin
from, box point, picked point or offset) moves neither; nothing is re-expressed then.

**The placement on the machine (DL-0102).** When the WCS axes, orientation or origin setting
changed (not when the origin only followed a resized stock or a moved workholding, which carries
the work with it as before):

- a placement by the WCS origin (or a picked placement with no point, which means the origin),
  when the origin moved, becomes a placement by the point where the origin was ("where the WCS
  origin was"), so the work stays on the machine;
- a placement by a point of the stock's, part's or fixtures' box follows the box sides onto the new
  axes (min and max swap on a flipped axis); with axes that are not square, it becomes a placement
  by the point it was at;
- a placement by the workholding's mount datum, or by a picked point, is physical already.

A lathe's WCS Z is its spindle axis: a new Z there chucks the part again, so `keepWorkInPlace`
re-expresses nothing for it, and lathe placements are left as they are.

**Linked workholding (DL-0101).** A setup that keeps its source's workholding carries a copy of the
source's values, in the source's WCS, posed from the source's pose. Its own copy is never
re-expressed (`keepLinkedWorkholdings` copies the source's again); a change of the source's WCS
re-expresses the source, and the copy follows. Stock from an earlier setup is the source's and is
not re-expressed either.

**`setOrientation`** now only sets the axes and the orientation; its `onWorkholding` argument and
the special case for a pick on the workholding are gone, since every change keeps the workholding.
A pick on the workholding that tilts Z onto a jaw's direction, refused before, is now a square
change like any other.

## Sources

- G. Strang, *Introduction to Linear Algebra*, 5th ed., Wellesley-Cambridge Press, 2016,
  section 8.3 (change of basis) and section 2.7 (permutation matrices).

## Deviations from sources

None.

## Correctness and tests

`tests/unit/document/WcsChangeTest.cpp` (tag `[wcs-change]`), on block_pocket in the test vise
(`vise_project.ocam`), checking after each change that every stock corner (a bar's ends and
diameter), every vise body and the project's place on the machine are where they were:

- box stock sized from the part: X picked along the part's Y (the jaws now close along WCS X, the
  rotation 90 becomes 0 or 180), then Default again (rotation 90 again); a flip of X; Z down (the
  vise's up is WCS −Z, the top offset is now the bottom one); Z from a side (the vise stands on WCS
  +Y, the stock becomes fixed), and back; a change of mode; axes typed; fixed box stock with Min,
  Centre and Max sides (sizes and sides on the axes they are now on); an origin moved to the part
  box's corner with an offset;
- a WCS not square to the current one: refused with the vise, project unchanged; refused with
  fixed stock; with stock sized from the part, the WCS turns;
- cylinder and hex stock, sized from the part and fixed: a turn about Z, Z along the bar, Default;
  the axis and flats follow (the vise on a cylinder within 0.01 mm, see below);
- a vise on a 4th axis (up along X): turns about Z and about X; the up is re-expressed;
- placements by the WCS origin, a stock box point and the workholding's mount: Z down, then an
  origin offset: the work stays on the machine; a WCS origin placement is now by the old origin;
- a second setup keeping the first's vise (DL-0101): the first's WCS turned, then the second's.

`tests/unit/document/WorkholdingTest.cpp`'s chuck on a mill now sets the chuck up after turning
the WCS, in an edit of its own: turning the WCS alone keeps the chuck where it was.

- the same through the commands (`commands::applyChange`, as the setup page commits a pick): Z
  down and back with a placement, and a refused tilt saying why with the project unchanged.

`tests/unit/document/WcsTest.cpp`: the vise turned by an X pick on its jaw (as before), and a Z
pick along a jaw edge, now kept in place rather than refused.

The GUI check `--wcs-turn-test` (`tests/gui`, ctest `gui.wcs_turn_keeps_vise`) chooses "X and Z
from picks" on the vise project's setup page, picks X on the block's top edge along Y in the top
view, checks the WCS turned a quarter, the jaws close along WCS X, and the vise bodies and stock
are where they were, and saves the window in the isometric view before and after.

No toolpath generated from the same inputs changes (only edits change): `kToolpathRevision` stays.

## Known limitations

- **Only square changes keep a workholding or fixed stock.** A WCS at another angle is refused
  while either is on the setup. Option 2 would lift this for the workholding, at the cost above.
- **Stock sized from the part may become fixed.** When the new axes would put its offsets or
  rounding on other sides, keeping it in place takes a fixed size.
- **A vise on round stock may close up to 0.01 mm apart.** Jaws close on the stock's mesh
  (`cylinderMesh`), a polygon whose corners are laid from the bar's base. A WCS that flips the
  bar's axis builds it from the other end, which mirrors the polygon when it has an odd number of
  sides, so the jaws may close up to the mesh's deflection (0.01 mm) apart. The stock itself is
  exactly where it was. Laying the polygon the same way from either end changes existing
  projects' stock meshes, and so their toolpaths' revision: left for a change of its own.
- **Operations are not re-expressed.** Their heights along WCS Z, tool orientations given in the
  WCS and picked geometry follow the new WCS as before: a WCS change changes the toolpaths, which
  are in the WCS.
