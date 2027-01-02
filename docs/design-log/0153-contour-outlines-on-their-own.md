# DL-0153: each outline of a 2D contour on its own side and to its own bottom

- **Status:** implemented (#661)
- **Module:** document (`Generate`)
- **Patent gate:** low; containment tests and grouping by height
- **Author(s):** OxCAM contributors

## Problem

`contourOutlines` united every closed outline of an operation that runs on one side into one region set, at
the lowest of their heights. Three faults came from there or beside it.

1. Floors or walls at different heights were all cut to the deepest one.
2. Outlines inside one another were lost or turned round. The edges of a pocket and of a bore in its floor
   made a region with a hole, and the hole was cut as an island. A boss's outline inside the part's outline
   disappeared in the union.
3. The automatic side of a picked edge was told from the loop it makes on a flat face across the tool axis.
   The foot of a wall with a radius below it is on no flat face, so no side was found and the operation's
   default was used: outside, also for a pocket.

## Approach

**Own bottoms.** With Bottom on Selected geometry, outlines at different heights (more than 0.001 mm apart)
stay apart, and each is cut to its own height plus the offset. Any other Bottom is one height for all
(ADR-0013). Open contours have their own heights in the same way. 2D pocket does the same with its floors.

Everything else follows from each outline being a pass of its own, as the two sides of an operation already
were: Top is the same height for all, step downs are spread from Top to each bottom, tabs are measured up from each
bottom, and each outline has its own leads and is checked against the part at its own depth. Closed
outlines are cut highest first. An outline whose own bottom is above Top is refused, as an
operation whose Bottom is above its Top is: Top is never raised for it.

**Outlines inside one another.** Each closed chain of edges is a loop of its own, and outlines on one side
are united only where neither lies inside the other. One inside another is its own pass. Outlines that
overlap or touch are united as before.

**Side.** A loop on no flat face takes the side told from the loop itself: `airSide` looks just inside and
just outside it, a little above and below its height. Bosses with a radius at the foot were cut outside
already, by the default. A side set with the gear button is used as set, on any outline.

Two outlines at one depth, apart from one another, give the same moves in the same order as before.
Chamfers share the code but not the change: they keep their groups by height, their union and their side.
