# DL-0034: Default operation heights

- **Status:** implemented
- **Module:** libs/document (heights), apps/opencam-gui (heights rows)
- **Patent gate:** low (no algorithm; conventions of CAM practice)
- **Author(s):** OxCAM contributors

## Problem

An operation has five heights: clearance, retract, feed, top and bottom. Each one is a
reference plus an offset. Until now, a "Default" reference meant something different for each
height and each strategy. Clearance and retract came from the setup, feed was 1 mm above the
material, and top and bottom were whatever the strategy chose. The interface showed only
"Default", so nobody could see what an operation would do without generating it.

## Approach

Every height is explicit. `defaultHeights(op)` gives a new operation its heights by type:

| Height | Default |
|---|---|
| Clearance | retract height + 0.2" |
| Retract | stock top + 0.2" |
| Feed | retract height; hole operations: each hole's top + 2 mm (the R plane) |
| Top | stock top for roughing (facing, 2D pocket, plunge roughing, 3D roughing); part top for finishing (2D contour, 3D finishing) |
| Bottom | part bottom; the selected floor or outline (2D pocket, plunge roughing, 2D contour); the part top (facing) |

A `Default` setting can still come from files of earlier versions. `effectiveHeights(op)`
replaces it with the type's default, both for generation and for display. The interface never
shows "Default". Editing any height stores all five explicitly.

The setup's own clearance and retract heights are no longer used. The project file keeps them
so that older files still load.

**Clearance from retract.** The clearance height may now be measured from the retract height.
The two are resolved in the order they refer to each other. Measuring each from the other is
an error.

**Feed height on entry.** The strategies enter every level a small clearance (1 mm) above the
material, as before. After a strategy runs, the document layer looks for rapids that come
straight down from above the feed height into the operation's top, to enter its first level.
Each such rapid stops at the feed height, and the rest of the way is fed. Entries to lower
levels keep the strategy's clearance. Before this change, the feed height set that clearance
for every level. With the feed at the retract height, each step down would then have fed about
5 mm of air.

**Entry gap (#263).** The small clearance is a parameter of the operations that come down
into the material level by level, on their Heights tab: **Entry gap**, 1 mm by default
(`kEntryClearanceKey`, read into `strategies::Heights::entryClearance`). It is how far above
the material each entry starts: a ramp or helix, a plunge, or a contour's feed down to its
lead-in. The material is the operation's top on the first level, the level above on the others
(a 3D roughing column's top), and the in-process stock's top where 3D flat finishing machines
rest. The tool also hops between entries in a level at that height. A feed height above it
still feeds the way down from there; where the entry gap is higher, the entry starts at
it, already at a feed: the higher of the two wins. 0 starts the entry at the material.

| Operation | What the entry gap sets |
|---|---|
| 2D pocket, wrapped pocket | start of each level's helix, ramp or plunge above the level above, and the hops between them |
| 3D roughing | the same above each column's top (the level above) |
| 3D flat area finishing | above the flat, or above the in-process stock over it with rest machining, or the top height |
| 2D trace | start of each level's ramp or plunge above the level above |
| 2D contour, chamfer | where the feed down on to each level's start (its vertical lead-in) begins |
| Wrapped contour | start of each level's plunge or ramp, radially |
| Bore (helical) | start of the helix above each hole's top, after the feed down from the R plane |

Thread milling has none: its helix starts at the thread's end inside the hole or past the boss,
reached by a feed down from the R plane (the feed height), not from above the material. The
cycles of drilling, tapping, reaming and boring bars start at the R plane. Facing, plunge
roughing and the 3D finishing strategies keep the fixed 1 mm, as do the links just off a cut
floor, the margin rapids keep from the part and the lowest retract height
(`Heights::feedClearance`).

An entry gap that puts the first level's entry above the retract height (or above the top
plus 1 mm where the retract height is lower, which the strategies already lift it to) is lowered
to it with a warning, as the feed height is. A bore lowers it to each hole's R plane the same
way. Flat finishing does the same where its entries start above the top height: over a flat
raised by its Z allowance, or with rest machining over in-process stock. It never lowers the gap
below 1 mm (`feedClearance`); where that still starts an entry above the retract height, the
warning says so and asks for a higher retract height. At the default nothing is lowered, so toolpaths of existing projects do not change.

**Holes.** The strategies' "R plane above hole" parameter is now the feed height, measured
from each hole's top (`HeightRef::HoleTop`). A feed height measured from anything else puts one
R plane over all the holes, as before. An earlier version's `retract_clearance` parameter
becomes the default offset.

The clearance height is where the tool travels from each hole of an operation to the next (DL-0009),
whatever their tops. It is used as set: a lower one, down to the retract height, shortens the travel.

## Correctness and tests

`GenerateTest` "operation heights and per-operation cutting values" checks:

- the default values and the per-type references;
- that a Default setting equals the type's default;
- the earlier versions' R plane parameter;
- that a pocket's feed-height plunges go into the top level only;
- that clearance and retract measured from each other fail.
- the entry gap: where the entry starts, above a lower feed height, and lowered to the
  retract height with a warning (#263). The strategy tests check each level's entry for 2D
  pocket, 2D contour, 3D roughing, flat finishing over rest stock and a flat's Z
  allowance (lowered where they are above the top height) and boring.

Drilling checks that the default R plane is 2 mm above the hole's top. `kToolpathRevision` is
2, so cached toolpaths are generated again.

## Known limitations

The 0.2" allowance is the same in metric projects (5.08 mm). Edit a height to change it. For
3D finishing contained to selected faces, top and bottom are now the part's top and bottom,
not the selected faces' range. The XY containment still applies, but levels above or below
the faces inside it are cut too.
