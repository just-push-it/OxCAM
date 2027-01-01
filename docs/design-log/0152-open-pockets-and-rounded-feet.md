# DL-0152: 2D pockets with open sides, and with a radius at the foot of their walls

- **Status:** implemented
- **Module:** libs/cad (`floorRim`), libs/strategies (`PocketRoom`, `pocket` on `PocketFloor`s),
  libs/document (`addRims`, `earlierPocketOrder`)
- **Patent gate:** low (citation only): the clearing is DL-0007's. This decides only which area the
  tool's centre may use at each level, where it goes down, and in what order levels are cut
- **Author(s):** OxCAM contributors

## Problem

A 2D pocket took the picked floor's outline as a wall all round and at every height (#660):

- a channel or a pocket that runs out of the part kept rounded corners at its opening, left the
  stock beyond it, and was entered by a helix in the middle of the stock;
- a pocket with a radius or a chamfer at the foot of its walls was cut only inside the flat part of
  its floor, so a strip as wide as the radius stood along the walls from top to bottom.

![Open pockets](../images/dl0152-open-sides.png)

Top views: the part, the cut before, the cut after (10 mm flat end mill, the stock a little larger
than the part).

![A radius at the foot](../images/dl0152-rounded-foot.png)

A section through a wall with a 3 mm radius at its foot.

## Approach

### Which sides are open

Nothing is set: the model tells. An edge of a picked floor's outline is open when the face next to
it does not rise there (`cad::floorRim`). So:

- the part's own side is open, and so is a step down to a floor nobody picked;
- a face that goes on at the same height and was not picked is open too;
- an island is never open, and a step to another picked floor is inside the opening (DL-0132).

### How far past the edge

- **Out to the stock's edge**, wherever that is, at the level's height: the tool's centre goes 0.1 x
  the tool's diameter past it, so nothing stands across the opening, stock outside the part included.
- **As wide as the opening and no wider.** With one open side the way out is straight, in the mean
  direction of the walls beside it (square to the opening where those two are more than 60 degrees
  apart). With a corner or three sides open, each end goes out square to its own edge.
- **Walls that lean apart** are followed a little past the edge, only as far as it takes for the
  tool to cut their last point; the rest goes straight out. No rounded corner is left at the edge and
  the cut is not widened with the walls.
- **The rest of the part is kept clear of.** What stands above the level in the way out is taken off
  it with the radial stock to leave, and so are the areas Collisions avoids (DL-0034). A piece of the
  way out that can then no longer be reached from the pocket is dropped.
- A ledge narrower than the tool is cut, with the tool's centre beside the part.

### Where the tool comes in, and at which feeds

1. Down in the air, 1 mm clear of the stock's edge, at the **plunge feed**.
2. Straight in to the first pass at the **cutting feed**. If the straight way is blocked, round the
   corner inside the area the tool may use.
3. If there is no way in from outside (a jaw right across the opening, say), by the **Entry** set.

Closed pockets keep the Entry set. Where a loop can be reached from what the same level has already
cut, the tool goes there from the cut, as before.

### A radius or chamfer at the foot

Faces at the edge of a floor that get steeper as they rise, or that lead to a steeper wall, are its
feet. At each level the tool may go as far towards the wall as its own shape allows: the tool's
bottom is taken as rings (one at the full diameter for a flat end mill; several up a corner radius or
ball), and each ring has to keep the radial stock to leave from what the part has at that ring's
height, the axial stock to leave added.

- Above the foot every tool cuts up to the wall.
- **A flat end mill** has one ring, at its tip. It stops where the radius is at the level's height:
  levels through the foot leave steps on it, and at the floor it stops where the radius starts, as it
  did. With one level for the whole depth nothing changes, since that level is at the floor.
- **A bull nose whose corner is no larger than the radius** cuts up to the radius at the floor too.
- A wall without a foot is as the floor's outline has it, drafted walls with a sharp edge at the
  floor included. Those pockets cut as they did, move for move.

### Order

**By pocket** finishes one pocket before the next, **By level** cuts every pocket at one height
before going lower, whatever the floors' heights. New operations are By pocket. Before this the
order was by level with the floors at one height (or all cut to one height) and by pocket otherwise;
`Document::open` gives an operation of an earlier project that order (project version 16).

### Smallest helix radius

Where the helix does not fit, it shrinks to what does, down to this. Its default is the helix
radius's own default, 0.8 x the tool's radius, so it does not shrink. In earlier projects an
operation with a Helix radius of its own gets that as the smallest too.

### Stay down between levels

Off by default. When on, and the straight way from the end of a level to the start of the next lies
over what has been cut, the tool rises to just above the next level's material instead of to the
retract height. Otherwise it retracts. A tool with a corner radius leaves ridges between its passes,
so its whole bottom has to clear what the level left, at the entry gap above it. With no entry gap it
retracts.

### Stock to leave

0.3 mm on the walls and the floor for new operations: the pocket is a roughing toolpath. An
operation of an earlier project that did not say keeps 0.

## Sources

- M. Held, *On the Computational Geometry of Pocket Machining*, Lecture Notes in Computer
  Science 500, Springer, 1991: the pocketing each area is cleared with.
- M. de Berg et al., *Computational Geometry: Algorithms and Applications*, Springer, 2008, ch. 15:
  shortest paths by a visibility graph, for the way in round a corner.
- The rest follows from offsets and set operations on the areas.

## Deviations from sources

None.

## Correctness and tests

- `tests/unit/strategies/PocketOpenTest.cpp`: the swept area at the floor against the opening out to
  the stock's edge, nothing beside it, no feed down into the stock, the feeds used; walls that lean
  apart, a jaw over half and over all of the opening, a part beside it, rest machining, both orders,
  the helix, staying down, and a closed pocket move for move.
- `tests/unit/document/PocketOpenDocTest.cpp` simulates the fixture `open_pockets.step` (corner,
  channel, island, step open on three sides, two depths; radius and chamfer feet with a flat, bull
  nose and ball end mill) against the part, with the stock level with it and 2 mm over it, and opens
  earlier projects.

## Known limitations

- A flat end mill leaves steps over a radius at the foot, one per level.
- Stock outside the part is cut out to its edge across the whole opening, however far that is.
- With Collisions set to stop, a jaw in the way out now stops an operation that kept inside the part
  before.
