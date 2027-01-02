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
  its floor, so a strip as wide as the radius stayed along the walls from top to bottom.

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
- a face that goes on at the same height and was not picked is open too, but the tool stops at it
  (below);
- an island is never open, and a step to another picked floor is inside the opening (DL-0132).

### How far past the edge

- **Out to the stock's edge**, wherever that is, at the level's height: the tool's centre goes 0.1 x
  the tool's diameter past it, so nothing is left across the opening, stock outside the part included.
- **As wide as the opening and no wider.** With one open side the way out is straight, in the mean
  direction of the walls beside it (square to the opening where those two are more than 60 degrees
  apart). With a corner or three sides open, each end goes out square to its own edge.
- **Walls that lean apart** are followed a little past the edge, only as far as it takes for the
  tool to cut their last point; the rest goes straight out. No rounded corner is left at the edge and
  the cut is not widened with the walls.
- **The rest of the part is kept clear of.** What the part has above the level in the way out is taken off
  it with the radial stock to leave, and so are the areas Collisions avoids (DL-0034). A piece of the
  way out that can then no longer be reached from the pocket is dropped. Whether the tool fits in the
  pocket at all is asked without those areas: one over the floor only leaves the levels above it.
- A ledge narrower than the tool is cut, with the tool's centre beside the part.

### A face beside the floor that was not picked

Where the part has a face beside an open side, level with the picked floor or lower, that face is not
this pocket's to cut. The tool goes over it only as far as the picked floor takes. What counts is the
part seen from above, straight out from the edge:

- a face is there when it is at least as wide as the tool's radius, however far below it is. A
  narrower one (a chamfer or a radius along the part's side) is none, and the cut goes on out;
- an edge with a face beside only part of it is split there.

Beside a face the tool's centre stays over the picked floor, its edge included. Past the edge it goes
only along a wall, as far as the wall itself: the last point of the wall is then cut. With a tool of
radius R and an angle a between the wall and the edge, inside the floor, that is R (1 + cos a) past
the edge, and R along the rest of it:

| 10 mm flat end mill | Past the edge |
|---|---|
| Along the edge, and at a wall square to it | 5 mm |
| At a wall 60 / 45 degrees to it | 7.5 / 8.5 mm |
| Wall along the edge, less than 10 mm away | 10 mm less that distance |

![A face that was not picked beside the floor](../images/dl0152-unpicked-face.png)

- Where the wall across is so near that the pass along it already goes over the edge, there is no pass
  along the edge.
- On out through the other sides the tool keeps off such faces too, but for the strip it has gone over.
- A radius or chamfer at the foot that goes on along the neighbour's wall is cut beside the picked floor
  only: it ends square to the wall where the picked floor does. The level above takes in what the one
  below it reaches there, so the tool goes down over what is cut.
- What rises from the neighbour, and a neighbour higher than the level (a Bottom below the floor), is
  the part's: the corner there stays round.
- With such faces beside every open side there is no way in from outside, and the Entry set is used.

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
  did. With one level for the whole depth nothing changes, since that level is at the floor. Fine
  step down takes off the ledge that is left.
- **A bull nose whose corner is no larger than the radius** cuts up to the radius at the floor too.
- A wall without a foot is as the floor's outline has it, drafted walls with a sharp edge at the
  floor included. Those pockets cut as they did, move for move.

### Fine step down

The last level stays off the wall by what the foot takes at the floor, and leaves a ledge as tall as
the step down (the whole pocket with one level). With a Fine step down the tool then goes back up, a
step at a time, to the top of the foot; the last step is there if the size does not come out even.

- At each step the area the tool may use is worked out as for a level. Only what no lower or equal
  height has reached is cut, and only beside a foot: a pocket without one cuts the same whatever is
  set. Steps that reach nothing new are left out, so a tool whose corner reaches the wall lower down
  stops there.
- Where a step reaches further than a stepover, it goes out in several passes, the nearest to the
  cut first.
- From one step to the next the tool rises where it is and feeds over. Where the next start is not
  near, it goes down in what is already cut, at the plunge feed. It never goes down into stock.
- Under a drafted wall the steps end at the top of the radius, not at the top of the wall. A radius
  the model has as several faces one over the other is one foot, as long as it gets steeper.

**Load.** Each step cuts with the tool's side, as tall as the ledge that is left above it. Cut area in
mm2 along the longest passes of a 10 mm tool at a 4 mm stepover, 10 mm deep:

| | Ordinary pass | 1st step up | 2nd | 3rd |
|---|---|---|---|---|
| 3 mm radius, 0.5 mm steps, flat, one level | 47 | 19 | 7 | 4 |
| 3 mm radius, 0.5 mm steps, flat, 3.3 mm levels | 16 | 6 | 2 | 1 |
| 6 mm radius, 1 mm steps, flat, one level | 48 | 36 | 10 | 7 |
| 6 mm radius, 1 mm steps, 1 mm corner, one level | 48 | 32 | 10 | 5 |

So the way up is lighter than the way down. The first step is the heaviest, and the larger the steps
and the radius the nearer it comes to an ordinary pass; it is never wider than one.

### Ridges with a bull nose

Passes a stepover apart leave the last two up to two stepovers apart in the middle. The clean-up
looked for what the full diameter misses, so a gap wider than the flat under the tool kept a ridge:
0.2 mm with a 16 mm tool with a 3 mm corner at 6.4 mm, its middle passes 12.4 mm apart over a 10 mm
flat. On a pocket's floor it now also looks for what the flat misses, and adds a pass there.

- Only on the floor: the next level takes off what one above it leaves.
- Where the stepover itself is wider than the flat, only gaps wider than the stepover count. The
  ridges between ordinary passes are the stepover's the user chose.
- A flat end mill has no such ridge and cuts as before. A ball end mill has no flat, leaves a ridge
  beside every pass, and gets no pass.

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
  the helix, staying down, and a closed pocket move for move; where each fine step reaches, and that it
  changes nothing without a foot; the floor against the flat of a bull nose, and flat and ball end
  mills move for move.
- The same file, `[pocket_unpicked]`: how far past the edge at each angle, over a level face and a lower
  one; narrow strips, an edge split between a face and none, a narrow face, a Bottom below the face,
  something rising from it, and a foot that goes on along it.
- `tests/unit/document/PocketOpenDocTest.cpp` simulates the fixture `open_pockets.step` (corner,
  channel, island, step open on three sides, two depths; radius and chamfer feet with a flat, bull
  nose and ball end mill, with and without fine steps) against the part, with the stock level with it and 2 mm over it, and opens
  earlier projects.

## Known limitations

- A chamfer the model has as two faces one over the other is not taken for a foot: neither gets
  steeper.
- Without a Fine step down the last level leaves a ledge over a radius at the foot.
- With a ball end mill the middle passes can still be up to two stepovers apart.
- Stock outside the part is cut out to its edge across the whole opening, however far that is.
- A deeper pocket wholly inside the picked floor is gone over whether it was picked or not.
- With Collisions set to stop, a jaw in the way out now stops an operation that kept inside the part
  before.
