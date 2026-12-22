# DL-0128: Thinned level outlines in Z-level roughing

- **Status:** implemented
- **Module:** libs/strategies (`thinned`, `zLevelRough` in `Pocket.cpp`); libs/geom2d (`thinLoop`,
  shared with the pocket loops' thinning, DL-0007)
- **Patent gate:** low (citation only). Polyline simplification and polygon offsets.
- **Author(s):** OxCAM contributors

## Problem

Z-level roughing (3D roughing and rest roughing) works level by level. At each level it has the
area the tool centre must keep out of (the part, traced from the drop cutter's height field by
marching squares) and builds from it the material to cut and the pieces of tool centres the
clearing works in. The traced outline has a point every grid step, along straight walls too:
about 2,500 points a level on a pocket with two posts and a hole (#371). Each offset with round
corners then adds an arc at almost every one of those points, so a level's piece of tool centres
reached about 11,000 points. Every offset of it, in the level's planning and in the clearing's
fronts, took about a second, and generation took minutes.

Invariants: the keep-out area must still hold all of the part, and a piece of tool centres must
hold only allowed positions.

## Approach

`thinLoop` drops a closed loop's points that lie within `eps` of the segment between the points
kept on either side (Douglas-Peucker): the loop is split at the point farthest from the first,
and each run keeps its farthest point from the segment joining its ends while that is more than
`eps`, then splits there. The distance is to the segment, with the projection clamped to its
ends, so a spur's tip that lies beyond the segment's end is kept. Every dropped point is within
`eps` of the loop that is left, and every kept point is a point of the original.

`thinned` thins every loop of an area this way and then offsets it by `eps`:

- grown by `eps`, with mitred corners, for the keep-out area: the original boundary is within
  `eps` of the thinned one, so the grown area contains all of the original; mitred (or squared at
  the miter limit) corners stand outside round ones, so this holds at corners too, without arcs
  that would add points back;
- shrunk by `eps`, with round corners, for a piece of tool centres: the shrunk area holds only
  points more than `eps` inside the thinned area, so it lies inside the original.

`eps` is the chord tolerance. `zLevelRough` thins each level's keep-out area as soon as it is
traced (grown) and each piece of tool centres before the clearing gets it (shrunk). The material
of a level is built from the thinned keep-out area and needs no thinning of its own.

## Sources

- D. H. Douglas and T. K. Peucker, "Algorithms for the reduction of the number of points required
  to represent a digitized line or its caricature", *Cartographica* 10(2), 1973, 112-122.
  DOI 10.3138/FM57-6770-U75U-7727.

## Deviations from sources

The original is for open lines; a closed loop is split in two runs at the point farthest from its
first point. Distances are to the segment, not the infinite line, so that removed points are
within `eps` of the result. The offset afterwards (grow or shrink) is ours: it keeps the
simplified area on the safe side of the original.

## Correctness and tests

Paths move by at most twice the chord tolerance, and never towards the part. The strategy and
document tests (`--label strategies`, `--label 'document|sim'`) and the toolpath performance suite
(`tests/perf`, simulated: no gouges) cover it. On the suite's Pocket Test part, 3D rough went from
106 s to 8.3 s on a test VM.

## Known limitations

At a very small Largest engagement angle (4 degrees on the Pocket Test part) the clearing still
takes over half an hour: its time goes to sweeping each trace's path every round, which thinning
the level's areas does not change.
