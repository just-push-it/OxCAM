# DL-0138: Parallel passes end at vertical walls

- **Status:** implemented
- **Module:** libs/strategies (`parallelFinish`, `RoundedEndPasses`), libs/document (`lowestTip`,
  `Document::parallelNote`)
- **Patent gate:** low; ending a drop-cutter raster where the contact leaves the cutter's rounded
  end is generic
- **Author(s):** OxCAM contributors

## Problem

3D parallel finishing (DL-0017) sampled its lines every eighth of the tool's radius. At a vertical
wall one sample is on top and the next on the floor, and the pass went straight between them:

- It cut into the wall, by up to 0.06 mm with a Ø6 ball and 0.13 mm with a Ø3 ball on a 7 mm wall.
- It leaned away from the wall on the way down. Avoid / trim (DL-0114) took the stretches where the
  shank was within 0.05 mm of the wall and kept the others, and each one was ramped in again. A Ø3
  rest pass on an 11 mm deep pocket took 7 h 41 min, most of it ramping through air.

A vertical wall is no work for a parallel pass in any case: only the side of the cutter touches it.

## Approach

The maintainer's rule: a pass goes on while the rounded end of the tool touches the part. There is no
angle to set.

- **Where it ends.** The drop-cutter surface already has the rounded end in it: a ball rolls over a
  sharp edge until its tip is a radius below it, and then the surface falls down the wall. The surface
  is followed by halving each step until its middle is within half the chordal tolerance, or it is
  0.1 µm wide. What still falls more steeply than 0.1
  degree from vertical, by more than 0.06 mm, is a wall, and the pass ends there. So it does where
  the tool touches nothing.
- **Negative stock to leave.** Where the surface less the allowance is below the part's lowest point,
  the tip is held at that point and the pass goes on, as it did.
- **Draft.** Any other wall is part of the pass, straight down and up, at the cutting feed.
- **Tools.** A bull nose rolls over by its corner radius. A flat end mill has none and stops at the
  edge. A cone rests on its sloping side everywhere, so it cuts as it did (`endsPassesAtWalls`).
- **Foot of a wall.** The floor is finished up to where the tool fits. There the side of the cutter
  meets what roughing left on the wall, one stepover wide, at whatever height is left.
- **Shank and holder.** With Avoid / trim, a pass also ends once where they hold the tool off the
  surface (`ParallelParams::lowest`), at the same clearances as the trim, which still runs after. When
  that leaves nothing, the passes are made without it and the trim refuses, naming what is in the way.
- **Order.** The areas between walls are cut one by one, the nearest first.
- **Links.** Between two passes, and between two stretches of a line, the tool stays down along the
  surface when that takes no more than twice as long as going up, over and down. Beside a wall the
  link keeps the height of its two ends and follows the wall in plan, never up or down it. A link that
  would leave the machining boundary on the way is a retract instead.
- **Beside a wall along the lines.** A line exactly at the tool's radius from a wall would be on its
  top and at its foot by turns, so the lines sit 0.14 µm further in.

Steep and shallow (DL-0082) and multi-axis finishing use the same function for their own zones, without
this (`endAtWalls` off).

## Saved projects

They get the rule when they are regenerated. Project format 8 changes nothing in the file. It tells
which files are from before, and opening one names its parallel operations once.

## Alternatives considered

- **A steepest angle** (60, 75 or 85 degrees), fixed or as a setting: leaves walls with draft
  unfinished, which parallel passes cut well.
- **Allowing the shank closer than 0.05 mm:** fewer breaks, and the pass still cuts into the wall.
- **Re-entering from just above the material left:** shorter ramps for lifts that need not be there.

## Correctness and tests

- **Strategy tests:** a part with a vertical wall and one with 1 degree of draft, with a ball, a bull
  nose and a flat end mill. Nothing is cut below the drop-cutter surface, the tip goes no further
  down the wall than its corner radius, the floor is cut up to a tool radius from the wall, and the
  wall with draft is cut without a lift. A chamfer mill's toolpath does not change. A flat at the
  part's lowest point is cut to its edge with a negative stock to leave too.
- **Document tests:** a plate with vertical holes and sides is not cut below the rounded edge, with
  Shank / neck on and off; a version 4 project names its parallel operations once.

## Known limitations

- With a machining boundary wider than the part, the passes end where the tool leaves the part, a tool
  radius past a vertical side. They used to go on at the height of the part's bottom, to the boundary.
- Avoid / trim keeps the shank off the finished part. It does not see material an earlier operation
  left on a wall, so the shank can rub that.
- The skin roughing left on a vertical wall stays, for a contour or steep and shallow finishing.
- A pass that stays down slides over what is finished already.
