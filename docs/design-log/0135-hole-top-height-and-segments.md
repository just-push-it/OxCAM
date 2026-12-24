# DL-0135: The Top height of hole operations, and hole segments

- **Status:** implemented
- **Module:** libs/strategies, libs/document (heights, hole selection), libs/cad (Features),
  apps/opencam-gui (heights rows)
- **Patent gate:** low (canned cycles, and faces that share an axis)
- **Author(s):** OxCAM contributors

## Problem

Two rapids went through metal that was still there (#530).

- Holes in the floors of two pockets have the same top, so the tool stayed at their R plane between
  them, 2 mm above the floors, and went through the rib between the pockets.
- A hole under a counterbore has its top at the counterbore's floor. The R plane was 2 mm above
  that, so a drill that ran before the counterbore was cut went down into it at rapid.

The heights did not help to see either. Feed and Retract offered "Top height" on operations that
had no Top row, where it quietly meant the stock's top.

## Approach

**Heights.** Every hole operation has a Top height. By default it is each hole's own top
(`HeightRef::HoleTop`), and the feed height (the R plane) is 2 mm above the Top height. A Top at one
height gives every hole that R plane, never below the hole's own top. Boring keeps the highest of its
selected holes as its Top (#473). A retract height measured from a Top that is each hole's uses the
highest of them. "Top height" is offered only where the operation has a Top row.

**Travel.** From hole to hole the tool goes up to the retract height, across, and down to the next
hole's R plane (`detail::approachHole`). Where a hole's R plane is above the retract height it travels
at the R plane. The retract height is always kept above the stock, so the clearance height adds
nothing between holes at different heights. Pecks, and the radial passes of one thread, still go back
to the R plane only.

In the program each hole is its own G99 cycle, cancelled (G80) and followed by rapids. G98 is not
used: the level it returns to depends on where the control stood when the cycle started.

**Include hole segments** (`include_hole_segments`, off by default). A hole's segments are the
cylinders, cones and tori of the model that are round about the hole's axis and turned towards it
(`cad::roundSegments`). A face counts however little of the way round it goes, so the end of a wider
slot counts above the end of a slot, and so does a pocket's rounded corner above a hole drilled on its
axis. Faces need not touch each other or the hole. What kind of feature a face belongs to is not worked
out. The hole's top is the top of the highest of them that is above it (`HoleTarget::segments`).

What is cut below the picked hole's own top does not change: the bottom, a bottom measured from each
hole's top, and the length of a thread all count from the picked hole. Two things follow the new top.
The Automatic cycle counts a drill's depth from it, so a hole may start to peck (until DL-0141, which
removed Automatic), and the helix of a bore starts above it.

An outside thread goes round a boss and a lathe's spindle drills on its own axis with nothing picked:
neither has the setting.

**Files of earlier versions.** The project format is version 5. Opening an older file keeps the value of
every height (`migrateHoleTops`): "Top height" becomes the stock's top, which is what it meant, and
the Top, which was stored but never used, becomes each hole's. A Feed that was not stored is still
2 mm above each hole's top. 0.5.3 would read a new file's Top height as the stock's top, so it
refuses the new version as made by a newer OxCAM instead.

## Correctness and tests

- `HoleOpsTest`, `BackEdgeTest`: the travel height of every hole operation and cycle, the R plane
  above the retract height, holes at different heights, and a hole's segments.
- `PostTest`: every built-in mill post, read back, crosses between holes at the retract height.
- `HoleSegmentsTest`: slot ends, a countersink and plain holes in one operation, with the setting off
  and on; the bottom and a thread's length unchanged; a Top of each kind; files of earlier versions.

## Known limitations

A hole under a pocket's rounded corner that shares its axis starts at the pocket's top, through air
when the pocket is already cut.
