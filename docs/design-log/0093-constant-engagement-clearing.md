# DL-0093: Constant-engagement clearing (experimental)

- **Status:** experimental, opt-in (`zlevel_rough` parameter `clearing_method` =
  `constant_engagement`; the default stays `traced`, DL-0018 and DL-0031)
- **Module:** libs/strategies (`clearLevelEngagement`, src/EngagementClearing.cpp)
- **Patent gate:** IP-0004 (engagement-controlled clearing, high risk; proceeding on the
  maintainer's decision, not cleared by counsel). Needs `needs-patent-review` before merge.
- **Author(s):** OxCAM contributors

## Problem

Clear one Z level of 3D roughing (the inputs of DL-0018: the allowed tool-centre area, the
level's material, the air, links) so that:

1. no move cuts with an engagement angle above that of a straight cut one stepover wide
   (θ\* = acos(1 − ae / r), ae the preset's radial depth): the stepover the user set is the
   largest radial depth any move takes;
2. nothing is left that some allowed tool position could reach (beyond the grid's resolution);
3. the engagement stays at θ\* for as much of the cutting as the material allows;
4. as little time as possible is spent not cutting (links, lifts, entries).

No feed or speed is changed (ADR-0004): engagement is controlled by the path's shape only.

## Approach

**The feed-direction field.** For a tool at P with material on its cutting side (the right when
climbing), the engagement is fixed by where the tool's circle enters the material: the arc from
the newly cut wall (beside the tool, at 90° to the feed) to the point C where the circle leaves
the material. For engagement θ\*, the feed direction is PC turned by 90° − θ\* (Jacsó et al.
2019). Followed step by step, this field hugs the material at constant engagement; its
streamlines converge on the constant-engagement path whatever the start, and the same rule gives
the lead-in and the transitions (ibid.).

**Measured on the in-process material.** The field is not solved analytically: the material is
the remaining stock on a grid (cells r/32, capped at 0.15 mm, as DL-0018), cut as the tool
moves, and the engagement at a position is measured on it, in the manner of pixel-based
engagement control (Dumitrache & Borangiu 2012): the part of the circle half a cell outside the
tool, on the half facing the motion, that lies on material (`CellGrid::contactAngle`). Each step
(r/10, at most 0.5 mm) takes the heading furthest into the material for which the engagement at
both ends of the step, facing the step, is within the limit; the headings are searched from the
deepest turn the turn limit allows (a turn of radius r/4) toward the cleared side, and the first
heading within the limit is refined by bisection. That is the field's direction wherever there is
material to hug (Jacsó's construction gives exactly the heading at which the measured engagement
reaches θ\*), and it holds the limit as a hard bound everywhere else: at the start of a cut, at
corners, next to leftover material, where an analytic offset would assume a boundary that is not
there.

The limit used is the angle of a cut one grid cell narrower than ae: the grid places an edge to
within a cell, worth about 2° at 60°; held to the angle of ae itself, an independent replay on a
0.1 mm grid read up to 4° over.

**Behaviour that follows from the rule.**

- Around a boss or in a pocket, the tool spirals round the remaining material without leaving it
  (outside in from the air, inside out from a helix). Engagement is θ\* except where there is
  less to take.
- At a wall (the edge of the allowed area) the heading into the material is not allowed, so the
  tool slides along the wall, taking the band there at whatever engagement it has (≤ θ\*).
- Round a convex tip of material the tool turns at its tightest and wraps it.
- Where every heading within the turn limit, and up to 60° further away from the material, is
  over the limit, the tool has run into a dead end (a corner of material against a wall, the
  junction of a front and a wall): the trace ends there. Turning away further and coming back
  made small loops that nibbled at the same corner.
- Where nothing is within reach (past a tip, or sent to a front a little way off), the tool
  steers for the nearest material, turned so that it comes up on the cutting side, closing in at
  up to 45° while it is more than a stepover off.
- A trace ends when the tool has cut nothing for 1.5 ae + π r/4 (the idle tail is dropped).

**Starts.** After each trace the remaining material is recomputed exactly (polygons less the
trace's sweep), and the next trace starts on a front: the loops of tool centres just clear of the
remaining material (offset by r + 1.5 cells), inside the area, in the cutting direction. A closed
front starts at its point nearest the tool; an open one (a front that runs into a wall) at its
start, so that the trace runs the whole front and meets any dead end last. Taking the nearest
point of an open front instead restarted next to the dead end again and again. The cost of a
start is its distance when a link at depth reaches it (four stepovers at most, `LevelLinks` of
DL-0018), else its distance plus four stepovers (a lift). A start whose trace removes nothing is
not tried again. A corner of material that ends traces in dead ends is thus taken in passes
parallel to its front, each from the front's start at one wall to the other, with a link back
through the cleared area between them: the trochoidal picture, without trochoids being planned.

**Closed areas** (no tool centre clear of the material): a helix (or a ramp on a circle) at the
point of the area furthest from its edge, of the helix radius (0.8 r by default) or the room
there less a cell; the trace starts at the helix's end, along it, and spirals out. Where no helix
of 0.3 r fits the area is left and reported (as DL-0018). A plunge entry plunges, and nothing
can follow within the limit (as DL-0018).

**End.** The level ends when no material within reach is left (pieces thicker than two cells and
larger than four cells' area), or no start is left. What is left within reach is reported as
DL-0018 does.

## Sources

- A. Jacsó, G. Matyasi, T. Szalay, "The fast constant engagement offsetting method for generating
  milling tool paths", *Int. J. Adv. Manuf. Technol.* 103 (2019) 4293–4305.
  doi:10.1007/s00170-019-03834-8 (the feed-direction field, its convergence, roll-in and
  roll-out handled by the same rule).
- A. Jacsó, T. Szalay, "Optimizing the numerical algorithm in FACEOM for generating 2.5D milling
  tool paths", *Int. J. Adv. Manuf. Technol.* 108 (2020) 2285–2300.
  doi:10.1007/s00170-020-05452-1 (step size, the concave corner limit).
- S. Ibaraki, D. Ikeda, I. Yamaji, A. Matsubara, Y. Kakino, S. Nishida, "Constant engagement tool
  path generation for two-dimensional end milling", Proc. 2004 Japan–USA Symposium on Flexible
  Automation (forward modification of each path point along its normal, and why a spiral-out
  path so modified leaves corner material).
- M.S. Uddin, S. Ibaraki, A. Matsubara, S. Nishida, Y. Kakino, "Constant engagement tool path
  generation to enhance machining accuracy in end milling", *JSME Int. J. Ser. C* 49(1) (2006)
  43–49 (the engagement angle as the control variable, the target from a straight cut at the
  stepover).
- A. Dumitrache, T. Borangiu, "IMS10-image-based milling toolpaths with tool engagement control
  for complex geometry", *Eng. Appl. Artif. Intell.* 25(6) (2012) 1161–1172 (engagement
  measured on a raster of the in-process stock; cited by Jacsó et al., abstract read).
- J.A. Stori, P.K. Wright, "Constant engagement tool path generation for convex geometries",
  *J. Manuf. Syst.* 19(3) (2000) 172–184 (cited by the above; abstract read).

## Deviations from sources

- Jacsó et al. integrate the field against an analytic contour (the previous pass's exit points
  splined). Here it is solved against the grid of the real in-process material, as a search for
  the heading, because the material between passes is not one contour: corners left behind,
  junctions with walls and several pieces at once are common in roughing, and an analytic
  boundary would be wrong there. The search costs more per step and makes the limit a hard
  bound.
- Jacsó et al. state that a concave contour tighter than r − ae, or a gap narrower than the
  tool, cannot be followed at constant engagement. Here those places end the trace (dead end)
  and the material is taken from its front by later traces at or below θ\*; the engagement
  there is below θ\* rather than above it.
- Ibaraki's backward modification (shaping the pass before the last so the last one is at
  constant engagement) is not used: roughing leaves an allowance, and the passes into corners
  above reach the walls.
- A turn-rate limit (radius r/4) keeps the path from zigzagging on the grid's noise; the papers'
  paths are smooth because their contours are.

## Correctness and tests

`EngagementClearingTest.cpp`, "constant-engagement clearing: never over the limit, nothing left
within reach": nine scenarios (an L-shaped boss, a round boss half a millimetre from the stock's
side, a square pocket, a closed slot 2.1 D wide, a pocket round an island, a star with sharp
corners, a boss filling the stock with thin bands, a triangular pocket with acute corners, two
bosses 1.3 D apart), each roughed and replayed on an independent 0.1 mm grid of the level's
material: the largest engagement of any feed move at the level (after 2r from a helix or ramp)
is within θ\* + 3° (the two grids' difference), under a millimetre of feed is over θ\* + 2°,
and under 2 mm² of material that some allowed position reaches is left.

`[.benchmark]` (run by hand) prints the same measurements for the traced clearing and this one;
`OCAM_BENCH_SVG=<dir>` draws each run (material, cuts, leads, links, what is left, samples
over the limit).

<!-- RESULTS -->

## Known limitations

- Experimental: not the default, no document-level tests yet, the patent gate is open.
- Generation is slower than the traced clearing on large areas: every step searches headings on
  the grid.
- Thin bands at walls left between the last loop round a boss and the wall are taken by
  separate traces in the other direction (climbing keeps the material on the right, so the band
  at the wall is on the wrong side of the loops round the boss).
- Fine levels and rest roughing use the same engine but have not been measured.
