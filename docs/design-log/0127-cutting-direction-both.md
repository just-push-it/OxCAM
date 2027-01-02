# DL-0127: Cutting direction Both in the adaptive clearing

- **Status:** proposed (#337)
- **Module:** libs/strategies (`EngagementClearing.cpp`, `Common.cpp`)
- **Patent gate:** low (citation only); cleared by the maintainer for #337 (2026-12-18)
- **Author(s):** OxCAM contributors

## Problem

A roughing operation's **Direction** says which side of the tool the material is on as it cuts:
**Climb** (the material on the right of the path, with the spindle turning clockwise) or
**Conventional** (on the left). #337 adds **Both**: either side, whichever the path finds
cheaper, to cut down on links and lifts where the cuts are many and short (high-speed roughing,
deep pockets). Both is meant to save links, not to change where material is cut. Each move is
still held to the engagement limit.

The roughing strategies and the direction each has today:

| Strategy | Direction today | Its passes |
|---|---|---|
| Facing | none: **Pattern** Zig-zag or One way | parallel lines; Zig-zag already cuts both ways |
| Plunge roughing | none | plunges: no side |
| 2D pocket | Climb, Conventional | closed offset loops (DL-0018) |
| Wrapped pocket | Climb, Conventional | closed offset loops on the unrolled surface |
| 3D roughing | Climb, Conventional | the adaptive traces (DL-0093) |

All use the same choice (`kDirections`, default Climb) and help text, so they are already
consistent. The work is Both, and where it pays off.

**Where Both changes nothing.** The 2D and wrapped pockets cut closed loops. A loop starts and
ends at the same point, so either direction leaves the tool in the same place for the next one,
and the links stay the same length. Both would cut those pockets the way Climb does: a choice
with no effect. Those strategies keep Climb and Conventional, and Both is offered only where it
shortens the path: the adaptive clearing.

**The adaptive clearing.** Its traces (DL-0093) follow a front of the material, keeping the
material on one side: the trace turns into the material, reads the engagement on that side of
the tool, and starts with a lead arc from the cleared side. A trace ends where the material is
done or against a wall. Under one direction, the next trace often starts at the other end of
the front just cut (the front's start, where it leaves a wall), so the tool links back along
what it just cleared. Under Both, the next trace may instead start where the last one ended and
run back the other way, as a zig-zag does.

## Approach

**One side per trace.** The side is a property of each trace, not of the level. Whatever the
trace does that depends on the side (which way it turns into the material, the side of the tool
the engagement is read from, the cleared side its lead arc comes from, the direction of the fronts
it starts on) uses the side of the trace being cut. Under Climb or Conventional every trace has
that one side, so the paths are the same as today.

**Starts on both sides.** Under Both, the fronts (the loops of tool centres just clear of the
material) are listed for each side: a closed front can start anywhere on it either way round,
and an open front at either end, running from that end. Each candidate start carries its side.
The candidates are ranked by the same cost as today (the time to get there, at depth or by a
lift), and the cheapest start of each side is found. The check of a start (allowed, clear of
the material, a way to it under material above) is the same for both sides.

**When the side changes.** A trace keeps the side of the one before it unless the other side
saves a lift: the cheapest start on its own side would be reached by lifting, and one on the
other side is reached at depth. Taking simply the cheapest start of either side was tried first,
on the test scenarios: it saved most of the lifts on open areas (the round boss near the side of
the stock: 28 lifts to 4, 240 s to 196 s), but in closed pockets, where a start of the same side
is near anyway, it turned at the end of nearly every trace and cut the pocket in more and shorter
traces (the triangular pocket 122 s to 133 s, the pocket round an island 256 s to 267 s).

**The helix** into a closed area turns the way Climb's does under Both: anticlockwise, the
material outside it on the right. The trace from its end spirals out on that side.

**The pass along the walls** keeps one side under Both: Climb's, the wall on the right. It is
the finish of the level's walls, so it keeps the cut that gives the better finish.

**Engagement.** Nothing changes: each step of each trace is held under the limit, read on the
side of that trace. A trace of the other side meets material cleared by the last one from the
other side; the stock knows what is gone, so the trace reads it as it is.

## Sources

- DL-0093 and its sources: the constant-engagement trace and its starts on the fronts.
- M. Held, *On the Computational Geometry of Pocket Machining*, LNCS 500, Springer, 1991,
  DOI 10.1007/3-540-54103-9: zig-zag and contour-parallel pocketing, and the links between passes
  that zig-zag avoids by cutting in both directions.

## Deviations from sources

The zig-zag of the sources alternates the direction of parallel passes in a fixed order. Here
the side is chosen per trace by the cost of reaching its start, so the order and the sides come
from the material left, not from a pattern.

## Correctness and tests

- Climb and Conventional give the same moves as before the change (the defaults keep today's
  toolpaths; no `kToolpathRevision` bump).
- Under Both, on each test scenario of DL-0093: the engagement stays within the limit as under
  Climb, and nothing within reach is left.
- Over the ten scenarios together, Both takes less time and fewer lifts than Climb (1516 s and
  41 lifts against 1561 s and 67 when this was written, 1257 s and 39 against 1261 s and 66 since
  Issue 653), and beside the side of the stock (the round boss near the side) it lifts less than half as
  often. One scenario on its own can come out a little either way: a trace taken on the other side
  changes the material the next ones meet (since Issue 653 the L boss 3% longer, the round boss 3%
  shorter).
- Top-view plots of Climb and Both side by side, before calling Both better.

## Known limitations

- Both is for the adaptive clearing only (above). It mixes climb and conventional cuts in the
  material, so where a material or machine needs one of them (a hard skin, a loose machine), the
  user keeps that one.
