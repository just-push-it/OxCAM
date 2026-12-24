# DL-0132: One 2D pocket with floors at different heights

- **Status:** implemented
- **Module:** libs/strategies (`pocket` on `PocketFloor`s), libs/cad (`sidesFromFloor`),
  libs/document (`selectedFloors`)
- **Patent gate:** low (citation only): the clearing is DL-0007's; this decides only which area is
  cleared to which height, and in what order
- **Author(s):** OxCAM contributors

## Problem

A 2D pocket refused floor faces at different heights, so a part with pockets of three depths
needed three operations (#510). Given floors, each an area with islands and a height, clear each
down to its own height:

- nothing outside the areas is cut, and nothing below a floor;
- a deeper floor inside or beside a shallower one (a stepped pocket) is not cut twice through the
  same air;
- no rapid or entry goes down through material that is still there;
- floors all at one height give the toolpath they gave before, move for move.

## Approach

### Which area is cleared to which height

Every floor is open from the top down to it, so at a height z the open area is the union of the
floors at or below z. That gives a recursion on a set F of floors, from material that stands to t:

1. **Opening.** Unite the areas of F. Each connected region of the union is a pocket of its own;
   take the floors in it, F'.
2. **Down to the highest floor.** Clear the opening of F' from t to its highest floor h (plus the
   axial stock to leave) with the levels, entries and clean-up of DL-0007. The levels are spaced
   between t and h.
3. **What goes deeper.** Repeat from 1 with the floors of F' below h, from t = h.

A pocket on its own never gets a level at another pocket's height. A stepped pocket gets one at
each step, and what goes deeper starts on the floor just cut. A floor at or above the Top height
has nothing to cut (a warning names it); what lies below it is still cut, from the Top.

### Order and links

Pockets are cut one after another, each to its deepest floor before the next: the first floor
picked first, then the nearest opening. Moves between them, as between levels, are at the retract
height, which is above the top of the whole operation.

### Joining the outlines

- **Shared edges.** A step from wall to wall gives two floors with a common edge, each outline
  traced on its own. The union could keep a hairline between them, and offsetting inwards by the
  tool's radius would keep the tool off it on both sides. What lies within 0.01 mm of both
  outlines is added to the union, so only the seam is filled and no outer wall moves (a full
  closing would round the islands' corners).
- **Holes in a floor.** A floor's area takes in the holes that go down from it (#475), so a
  deeper floor inside a shallower one lies in its area.
- **Drafted and filleted steps.** The lower floor then ends short of the step's upper edge, and
  the slope between belongs to neither. `sidesFromFloor` walks from a floor over shared edges
  through the faces that rise from it and end no higher than the highest floor picked, and stops at
  flat ones. A connected run of their plan views joins the opening when it touches floors at two
  heights and ends at or below the opening's floor. One that touches a single floor is the fillet
  at the foot of that pocket's own walls and is left alone, as it is with one floor picked.

### Material left standing

The level above a deeper pocket may leave some of its material: the chosen entry did not fit, or
an obstacle was in the way (DL-0034). The area the last level swept is compared with what the tool
can reach in the deeper pocket (with rest machining, only where material remained). If something
stands there, that pocket starts from where the one above it started, not from its floor.

Rest machining (DL-0013) looks for a deeper pocket's material only up to the floor just cut:
the simulated stock is from before the operation and still has what this operation cut above.

### The entry does not fit

A connected piece of the tool-centre area that the entry chosen could not go into, and that no cut
went into at any level, is a pocket left uncut (DL-0007). The warning names its floor's height, with
one floor picked too. A pocket cut in part gets none.

### The Bottom height

With Bottom at the selected geometry (the default), each floor is cut to its own height plus the
offset. Any other reference is one height the user set, and all the floors' areas are cut to it as
one pocket (ADR-0013).

## Sources

- M. Held, *On the Computational Geometry of Pocket Machining*, Lecture Notes in Computer
  Science 500, Springer, 1991: the pocketing each area is cleared with.
- The rest follows from set operations on the areas.

## Deviations from sources

None.

## Correctness and tests

- `tests/unit/strategies/PocketFloorsTest.cpp` cuts a height map along the toolpaths and checks
  that every reachable point is at its floor, none is below it, none is cut outside the areas and
  no rapid goes into material: separate pockets, a step inside a floor, a step from wall to wall
  (straight, curved, drafted), islands, stock to leave, step downs, a pocket too narrow for the
  tool, a level an obstacle stopped, rest machining, and 40 random stepped pockets. One case
  checks that floors at one height give the same moves as before.
- `tests/unit/document/PocketFloorsDocTest.cpp` simulates the fixture `stepped_pockets.step` and
  checks the stock over each floor and the comparison with the part, and the Bottom height.

## Known limitations

- An island lower than the floor next to it is kept out of over its whole height unless its top
  is picked too, as with one floor.
- The fillet at the foot of a wall is left, as with one floor: finish it with a 3D operation.
- A side where the pocket runs out of the part is a wall like the others, as with one floor: the
  tool does not go past it, so its two corners keep the tool's radius.
- Plunge roughing still takes floors at one height.
