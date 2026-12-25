# DL-0103: Stock axes: a mill setup as a tree, the WCS a leaf

- **Status:** implemented
- **Module:** libs/document (`StockAxes`, `Setup::stockAxes`, `stockAxesOf`, `keepStockAxes`,
  `setStockOrientation`, `setOrientation`, `keepPlacementsInPlace`, `workBox`, `workBoxPoint`, `resolveStock`,
  `posedAroundStock`, `withPlacedWorkholding`, `workUp`), apps/opencam-gui (setup page: Stock
  axes, WCS axes; workholding dialog; placement panel)
- **Patent gate:** low (citation only). Composition of rigid frames.
- **Author(s):** OxCAM contributors

## Problem

Everything in a mill setup was laid out along the WCS axes. The stock was sized and placed on the
part along them (DL-0038: its axis, which end gets the extra length, the side offsets), the
workholding stood along one of them (DL-0100), and the box points a placement mounts the work by
were taken along them (DL-0102). The WCS was the root of the setup, so turning it moved things
that have nothing to do with it: with a bar lined up on the part and a chuck holding the bar on a
4th axis, flipping WCS X to point the way the machine's X does swapped the bar's long end to the
part's other end and took the chuck there too. The part "flipped in the stock". Getting one
relation right undid the others.

A setup is a chain of things each held by the next:

    part <- stock <- workholding <- machine

Each relation should be set once and stay when another is changed, and the WCS is not in the chain
at all: it is where the program's coordinates are measured from.

## Approach

**Stock axes.** A mill setup has its stock's axes, `Setup::stockAxes`: unit X and Z in the
project frame (the part's frame), with how they were chosen (the part's own axes, or X or Y and Z
from picks on the part or a fixture model, as WCS axes are picked, DL-0038). Everything that was
laid out along the WCS axes is laid out along them:

| relation | set by | along |
| --- | --- | --- |
| part in stock | the stock axes; `Stock` (axis, sizes, positions, offsets) | stock axes |
| stock in workholding | `SetupWorkholding` (`up`, `rotation`, shift, grip) | stock axes |
| workholding on machine | `SetupPlacement` (`mountBox` points) | stock axes |
| WCS | `WcsOrientation`, `WcsOrigin` | its own; nothing hangs on it |

`resolveStock` and `stockAroundPart` take `stockAxesOf(setup)` where they took the WCS axes.
`posedAroundStock` poses the workholding in the stock frame (the stock axes at the WCS origin) and
takes the pose into the WCS at the end; with the stock along the WCS the frame is exactly the
identity and nothing is computed differently. The box mount points of a placement
(`withPlacedWorkholding`, the placement panel's markers) are points of `workBox` along the stock
axes, and a work without a workholding stands up along the stock's Z (`workUp`). Along stock axes
turned from the part's own, the part is measured itself, not the box round it (DL-0143).

**The WCS is a leaf.** `setOrientation` turns only the WCS. The hack that turned a workholding
back when the WCS was turned by a pick on it (`onWorkholding`) is gone, with its refusal to tilt
Z by such a pick: the workholding no longer stands along the WCS. The origin's reference stays
the same point where that is exact: a picked point's offset is taken into the new axes, and a box
point is named again along the new axes when they are the old ones reversed or in another order
(a flip, a quarter turn), because the box of anything along permuted axes is the same box. So a
flip of X leaves the origin at the same corner of the stock, now called its other side.

`OrientationMode::Default` on a setup with stock axes means the stock's axes: the WCS lies along
the stock unless it has picks of its own.

**Children keep to their parent.** When the stock axes turn on the part (`keepStockAxes`, run by
`Document::modify` like the other keepers):

- the stock and the workholding turn with them, by construction;
- a WCS that follows the stock, and was not set in the same change, turns with them;
- a placement left as it was is turned back by as much. The placement turns the project frame
  (the part) onto the machine, `R`; with stock axes `S` the stock sits on the machine as `R S`.
  For new axes `S'` the rotation becomes `R' = R S S'^T`, so `R' S' = R S`: the stock and what
  holds it stay as they are on the machine and the part turns inside them.

**A placement by the WCS origin** (issue #70). `MountPoint::WcsOrigin`, and a picked placement
without a point, put the WCS origin on the machine, so a new origin would move the work. When a
change sets the WCS (its axes, orientation, Origin from or a typed origin) and the origin moves,
while the placement and the stock axes stay as they were, `keepPlacementsInPlace` (run by
`Document::modify` after the origins are kept) places the setup by the point where the origin was
(`MountPoint::Picked`, "where the WCS origin was"): the work stays on the machine. That point is
where the WCS as it was puts the origin on the project as changed, so a part, stock or vise moved
in the same change still carries the work with it; an origin that only follows them (a resized
stock, a moved vise) carries it as it was placed by it. The setup page's edits go through the
commands (`commands::applyChange`, ADR-0010), one after the other (models, then setups); their
expected result keeps the placement the same way, measured on the project the commands made, so a
change that moves the part and sets the WCS gives what the two edits one after the other give.
Lathes are left as they are: their WCS Z is the spindle axis.

**Files of earlier versions.** A setup without `stock_axes` had its stock along its WCS. When a
project is read, and on any change, a mill setup without them gets the WCS axes it has (as they
were before the change), so nothing moves; its WCS orientation, picks and flips stay as they are,
and from then on turn only the WCS. Setups made through a `Document` start with the stock along
the part's own axes and the WCS along the stock. One whose stock comes from an earlier setup starts
with that setup's stock axes, picks included (#567); for another part, with their directions and no
picks ("As set"), as the picks are on a part it does not have. Only adding a setup does this:
choosing "From earlier setup" later leaves the axes as they are. A `Project` handled without a `Document` (the
tests' fixtures, an agent's merge of a setup without the field) keeps the old meaning: unset is
the WCS axes.

**Lathes** have no stock axes: a lathe's stock lies on its spindle axis, which is the WCS Z, and
turning operations take it there. `keepStockAxes` clears them on a lathe setup.

**The setup page** shows the sections in the order of the chain: Stock, Workholding, WCS. Stock
has "Part in the stock" with the Stock axes (the part's own, from picks with a Flip each, or "As
set" for the axes kept from an earlier file). WCS has "WCS axes" (the stock's axes, or picks),
and its Flip says nothing else moves. Directions in the stock and workholding rows are named
"stock X" where they said "WCS X" (still "WCS" on a lathe).

No toolpath changes from the same inputs: `kToolpathRevision` stays.

## Sources

- R. M. Murray, Z. Li, S. S. Sastry, *A Mathematical Introduction to Robotic Manipulation*, CRC
  Press, 1994, chapter 2 (rigid motions and their composition).

## Deviations from sources

None.

## Correctness and tests

`tests/unit/document/WorkholdingTest.cpp`, "the WCS turns without moving the stock, the chuck or
the placement" (tags `[tree]`, `[wcs]`, `[workholding]`), on `rotary_project.ocam`: a bar along X,
60 mm longer at its held end only, in a chuck facing +X, mounted on the 4-axis mill by the middle
of the stock's -X end, the origin on the stock's box with an offset.

- Read from the file, the setup has stock axes equal to its WCS axes.
- WCS X flipped (as the page's Flip does): X and Y reverse, and the stock shape, every workholding
  part in the project frame, the project on the machine and the origin's point are unchanged; the
  origin's box point and offset are named along the new axes.
- WCS Z along the bar (a quarter turn): unchanged again.
- The stock axes round-trip in the project file.
- The stock turned end for end on the part: the bar's base and axis are at the part's other end,
  the chuck with it, and the stock's axes and the chuck's orientation on the machine are as
  before; a WCS set by picks stays on the part.

`tests/unit/document/WcsChangeTest.cpp` (tag `[wcs-change]`, issue #70), on block_pocket in the
test vise (`vise_project.ocam`), checking after each change that every stock corner (a bar's ends
and diameter), every vise body and the project's place on the machine are where they were, and
that the stock and workholding values are as they were: a pick turning X onto Y, a flip, Z down, Z
from a side, a tilt at no square angle, a change of mode and Default again; typed axes; a new
origin. For box stock sized from the part and fixed with Min, Centre and Max sides; cylinder and
hex stock, sized and fixed; a vise on a 4th axis (up along X), also with Z along that axis; a
second setup keeping the first's vise (DL-0101). A placement by the WCS origin, by the origin as
a picked placement without a point, by a stock box point and by the workholding's mount: through
every turn, a new Origin from and a typed origin, the work stays on the machine, and a placement
by the origin is now by the point where it was; a resized stock still carries it. The same turns
through the commands, as the setup page commits them, and a part moved in the same change as a
turn or a new Origin from, through the commands, as the two edits one after the other.

The GUI check `--wcs-turn-test` (`tests/gui`, ctest `gui.wcs_turn_keeps_vise`) places the vise
project's setup by its WCS origin, chooses the WCS axes "X and Z from picks", picks X on the
block's top edge along Y in the top view, and checks the WCS turned a quarter and its origin
moved, the vise's values, bodies and the stock are as they were, the work is where it was on the
machine and placed by the point where the origin was; it saves the window in the isometric view
before and after.

`tests/unit/document/WcsTest.cpp`: X of the WCS from an edge of the vise turns the WCS and leaves
the vise's rotation and its parts as they were; Z along the jaws, refused before, tilts the WCS
and moves neither the stock nor the vise.

Two tests turned the WCS to turn the stock or the workholding (a stock model upside down in a
chuck; a second setup's own vise): they now turn the stock axes with it.

## Known limitations

- **Mounting by the WCS origin becomes mounting by a point.** A change of the WCS that moves the
  origin of a setup placed by it changes the placement to the point where the origin was, so the
  page then shows a picked point, not the WCS origin. A change that turns the stock axes in the
  same edit is left to `keepStockAxes`.
- **A default placement is not turned back.** A setup without a placement of its own sits with
  the project axes along the machine's; turning its stock axes turns the stock and workholding on
  the machine. Placing the setup (Place on machine) fixes them there.
- **The workholding stands along a stock axis** (DL-0100): six directions. Another angle is set
  by the stock axes.
- **Lathes** keep the stock on the WCS Z.
