# DL-0093: Constant-engagement clearing

- **Status:** implemented; the only clearing of the 3D roughing operation (`zlevel_rough`).
  It was first an experimental, opt-in choice (`clearing_method` = `constant_engagement`)
  beside the traced passes of DL-0018 and the medial circles of DL-0031; on the maintainer's
  decision (2026-11-30) it replaced both, their code and parameters (`clearing_method`,
  `open_areas`, `link_lift`) removed. Projects that kept those parameters load without them.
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

The entry into a closed area is the exception to 1: a helix or a ramp into solid stock cuts on
all of the tool's front whatever its path (as in DL-0018 and DL-0031), at the ramp feed the user
set for it and at the ramp angle's axial depth; the limit holds from its end. A plunge entry
likewise, and nothing can follow it within the limit, so the area is then left and reported.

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
engagement control (Dumitrache & Borangiu 2012): the part of the front half (facing the motion)
of a circle one cell outside the tool that lies on material, in 0.5° samples. Each step (r/10,
at most 0.5 mm) takes the heading furthest into the material for which the engagement is within
the limit at both ends of the step, facing the step; the headings are searched from the deepest
turn the turn limit allows (a turn of radius r/4) toward the cleared side, and the first heading
within the limit is refined by bisection. That is the field's direction wherever there is
material to hug (Jacsó's construction gives exactly the heading at which the measured engagement
reaches θ\*), and it holds the limit as a hard bound everywhere else: at the start of a cut, at
corners, next to leftover material, where an analytic offset would assume a boundary that is not
there.

What made the bound hold on an independent replay (each found with it; material off the cutting
side is counted on the second grid below, the material worth cutting: the film along a wall, met
ahead in an inside corner, is contact but next to no depth of cut, and counted it stopped the
wall pass at every inside corner):

- **The grid holds all the material a tool position can touch**, up to the part's allowance.
  DL-0018 takes the material less the forbidden area shrunk by r less two cells; in an acute
  corner of a pocket that closes the corner, the stock there counts as part, and the tool met it
  at 89° where the grid read 58°. (The traced clearing builds its grid the same way.)
- **The ring is a cell outside the tool**, not half a cell: the grid places an edge to within a
  cell, and half a cell out a turn into the material read up to 4° under an exact replay.
- **A turning step's end is also checked facing its end tangent** (the path is cut as arcs, whose
  direction at the end is turned half the step's turn past the chord).
- **Where the engagement changes across a step, or comes within 10° of the limit, its quarter
  points are checked too**: passing the tip of a corner of material a step read 66° at its start,
  45° at its end and cut 72° between them.
- **A step stays under the limit by the engagement's change over a cell of travel**: the grid
  places an edge to within a cell, which is worth that much where the engagement changes fast
  along the path (entering an acute corner, a step read 28° to 58° and the replay 66° at its
  end). Cutting at a steady engagement is not affected.
- **A cut clears on the engagement grid only the cells its disk takes whole** (their centres
  half a cell inside its edge), so the edge an earlier cut left errs toward too much material.
  Cleared by their centres, that edge stood up to half a cell inside where it was, and a cut
  running nearly along it (a slice across a narrow channel, a third of a millimetre on from the
  last) read it 12° under: 58° on the grid, 70° on the replay, where the limit was 66°. Where
  two circles of nearly the same radius cross, a small error in either moves their crossing a
  long way round them. (The second grid below, which decides whether a trace still has work,
  is cleared by the tool's own disk: what is left there is a real rim.)
- **The limit is θ\* − 1°**, for what remains of the two grids' difference. (It was 2° while
  the engagement grid cleared by cell centres; the scenarios' worst is now under the limit.)

**On the cutting side.** Climbing, the engaged arc starts beside the tool on the side of the
finished wall and runs forward from there: a step is within the limit only when all the material
in its front half lies within that window (from the side to the limit's angle, a sample or two of
the grid's noise allowed), not just when the total is under the limit. Material outside it (the
far side of a band the tool is crossing, material ahead on the other side) means the tool is
crossing it or cutting conventionally. Measured by the total alone, a band narrower than the tool
never brought the engagement to the limit: on the maintainer's titanium part (1/2" end mill, half
its diameter stepover) the level over the rim's top face, a band narrower than the tool, was cut
in small circles all along it, the tool turning across the band and back again. It is now cut in
one pass along it.

**Leads and links.** Each cut is entered along a quarter arc tangent to it from the cleared
side and left along one turning off to the cleared side (lead-out, at the lead feed like the
lead-in), both of the operation's lead radius (`lead_radius`, 0.05" by default; half that where
it does not fit; 0: none) and both held to the limit like any step. A link at depth is given the
tool's heading at the end of the lead-out and the entry's direction, so `LevelLinks` turns it
tangent out of the one and into the other where that is clear (an arc, a straight and an arc).
With leads of a tool radius the turns of a link wound into loops between a lead-out and the next
entry arc; at 0.05" they do not.

**Walls.** After the traces, a last pass runs along the edge of the area (at the allowance) round
every loop of it that has material within the tool's reach anywhere along it: the films and the
wedges the traces leave at the walls (pieces too thin or small to be worth an entry), taken in one
contour with a lead in and out, round the outside corners and into the inside ones as far as the
tool goes. Each step is held to the limit (a thicker piece against the wall stops the pass there,
with a lead-out, and it goes on past it). Pieces of a loop were first run apart, each with its
own entry and link: in a pocket the way across from one piece to the next crosses the part at the
lobes and bumps and went over the retract height, so a loop is now run all the way round (37 full
retracts on the titanium part to 18). The pass costs time: on the titanium part (1/2" end mill,
half its diameter stepover) the estimate went from 393 s to 547 s, a contour round every wall at
every level (the traced clearing 489 s, which leaves the films).

The pass was then cut down to what it is for. It runs only along the stretches of each loop with
material within the tool's reach (widened by a tool radius each way for the way in and out), and
a gap between two stretches is run through along the wall when that takes no longer than a lift
(below). It runs a cell inside the area's edge, so each of its points lies in a cell the links'
grid of the area holds (on the edge itself a point's cell could read as outside, and the move to
it lifted and fed down the level's depth). At a bend of the wall the tool turns on the spot, so
the engagement there is also read facing the way on (facing the way in alone, a wedge in a corner
of a pocket read 74° and cut 97°). Steps under half the trace's step are passed over (at a vertex
of the edge two points 0.01 mm apart read as a jump in the engagement along the path and stopped
the pass). Where more stands ahead than the pass may take, a slice of it is traced off from there
by the traces' own rule, and the pass comes in again where it stopped; a slice that would take
under 0.3 mm² is not cut, and the pass stops there with a lead-out and goes on past it as before.

**Smooth steps.** Where going straight on is within the limit and the heading chosen is within
1.5° of it, the tool goes straight on: chosen on the grid, the heading wandered by fractions of a
degree step to step, and the path showed it as jitter. (Smoothing a trace afterwards and cutting
it again was tried and dropped: a point kept where its smoothed one was refused had been checked
against the material as it stood when it was traced, and the square pocket's spiral cut 68°.)

**Two grids.** The engagement is read on all the material a tool position can touch, the rim
along the walls included (above); whether a trace still has work is judged on a second grid of
the same cells holding only the material worth cutting (less that rim), and cutting clears both.
Judged on the first, the rim along a pocket's walls kept a trace sliding round them after its
corner was done: it ended far from the corner's next pass and lifted back (14 lifts in the
square pocket, 4 now; 100 s to 78 s).

**One turning rule.** The heading may turn into the material only by the turn limit a step (a
turn of radius r/4: the path turns, it does not zigzag on the grid's noise) but away from it by
up to 60° (turning away only lowers the engagement: an inside corner of the material becomes a
corner of the path). The trace ends where no heading in that window is within the limit (a dead
end: a corner of material against a wall), or where no heading in it would cut anything (the
material is done there: past its end, or round its last tip). Everything else follows from the
field:

- Around a boss or in a pocket the tool spirals round the remaining material without leaving it
  (outside in from the air, inside out from a helix), at θ\* except where there is less to take.
- At a wall (the edge of the allowed area) the heading into the material is not allowed, so the
  tool slides along the wall, taking the band there at whatever engagement it has.
- Round a convex tip of material the tool turns at its tightest and wraps it.
- A corner of material that ends traces at a dead end is taken in passes parallel to its front,
  each from the front's start at one wall to the other, with a link back through the cleared area
  between them: the trochoidal picture, without trochoids being planned.

**Entries (roll-in).** A trace starts on a front (below) at a tool position just clear of the
material, heading along the front with the material on the cutting side: the initial condition of
Jacsó et al., from which the field rolls the tool into the cut. The tool gets there along a
quarter arc from the cleared side, tangent to the front there (the lead radius, else half of it,
the first that cuts nothing and stays in the allowed area; else none, and with a lead radius of 0
none: see Leads and links), at the lead feed; it is linked or lifted to the arc's start. The first version had no planned entry: the tool was put
near the front and the trace's rule (and a steering mode toward the nearest material) found the
material, which drew loops wherever the material was behind the tool or was only a speck, and
needed rules for how long to look, which starts to give up on, and when to retry them. The trace
ends (roll-out) by the rule above; the idle tail after the last cut is dropped.

**Starts.** After each trace the remaining material is recomputed (polygons less the trace's
sweep, at 0.01 mm, the outline then simplified to 0.005 mm: kept exact, it gained the vertices of
every trace's sweep, and the polygon operations on all of it each round were nearly all the
generation time, 4 min for the island scenario). The material worth an entry is what an allowed position reaches, less films
under two cells within six cells of the edge of what the tool reaches (the in-process stock's
resolution at the allowance; a film further in is the web two cuts meeting leave between them,
standing the level's full height, and counts) and pieces under 0.3 mm² (at r²/20 the crescents a
thin cut leaves between passes on a face stood); its fronts are the loops of tool centres just clear of it
(offset by r + 3 cells, from an outline simplified to 0.02 mm: the exact outline, with a bump at
every step of every trace, made this offset most of the generation time), inside the area, in the
cutting direction, checked clear on the grid. A closed front starts at its point nearest the
tool; an open one (a front that runs into a wall) at its start, so the trace runs the whole front
and meets any dead end last (taking the nearest point of an open front restarted next to the dead
end again and again). The cost of a start is its distance when a link at depth reaches it, else
its distance plus the longest link (a lift). Links at depth (`LevelLinks` of DL-0018) go up to eight
stepovers (as the traced clearing's) or two diameters, whichever is longer: the passes all go one
way, so the way back to the next pass across what was just cleared is long, and at four tool radii
the passes across a pocket's lobes on the titanium part each ended in a hop (111 lifts in all,
21 now; the traced clearing 22). A
start is tried on the grids first and undone: one whose trace would take under 0.3 mm² costs no
move and is not tried again, nor one within a quarter of the tool's radius of it (at a wedge
against a wall each entry took less than the one before: 447 cells, 291, 134, 79, 22, 10, 7, 4, 1,
each with its link and lead-in; what is left there is the wall pass's).

**Travel: the user's stay-down distance.** Getting from one cut to the next is a way at depth
cutting nothing (`LevelLinks`: straight, or an arc, a straight and an arc, or round what stands in
the way) at the cutting feed when it is no longer than the operation's **maximum stay-down
distance** (`max_stay_down`, 20 mm unless set; 0: every link lifts), else a lift. The tangent way
(arc, straight, arc) is held to it too, not only the straight distance. The same limit bounds a
cutting link (below), a start under material above the level, and a gap the wall pass runs
through instead of lifting. A way that would cut material lifts whatever its length
(`LevelLinks::clearLine` / `clearWay`). (#74; before, the limit was weighed on time: a way at
depth as long as a lift up, across and down at the machine's rapid rate would take, and half as
long again, or eight stepovers or two diameters with no cutting feed set. Hidden from the user, it
was replaced by the parameter on the maintainer's request.) The **retract type** (`retract_type`)
chooses how high a lift goes: `minimum`, the lowest that is safe (DL-0018's cases 2 to 4: just
off the floor, the approach height, over the retract height); `full`, always over the retract
height. The candidates for the next start are still ranked on time, a way at depth (where it is
within the stay-down distance) against a lift at the machine's rapid rate where the setup has one
(`Context::rapidRate`; the toolpath's cache key holds it for this clearing only), else the time
estimate's default (10 m/min): it only orders the starts. Nothing here changes a feed
(ADR-0004): a way at depth is at the cutting feed as set.

- A move of up to two steps is fed directly (the next cut starting where the last ended read as
  a lift: the tool touches the stock there, so no way is clear).
- A short way through material that is within the limit is cut (a cutting link) instead of
  lifting over it.
- A lift comes down at rapid at the nearest point clear of the stock for a rapid, with a clear or
  within-limit way from there to the entry at depth, and only the feed clearance is fed: coming
  down on the entry itself, next to the material, was fed from the top of the stock (11 feed
  plunges of the level's depth on the titanium part, 20 s of 93 s).
- Within a level, the pieces of the area are taken nearest first from where the tool is (they
  were taken in the order the area's polygons came in).

**Cells.** The grid's cell is the clearing's (DL-0018) or a twelfth of the stepover where that is
smaller, between 0.03 and 0.15 mm: at a tenth of the diameter the limit is 37°, and a cell of the
default size was 5° of it.

**Closed areas** (no tool centre clear of the material): a helix (or a ramp on a circle) at the
point of the area furthest from its edge, of the helix radius (0.8 r by default) or the room
there less a cell; the trace starts at the helix's end, along it, and spirals out. Where no helix
of the smallest helix radius (0.3 r unless set) fits the area is left and reported (as DL-0018). A plunge entry plunges, and nothing
can follow within the limit (as DL-0018).

**End.** The level ends when no material worth an entry is left, or no start is left. What is
left within reach was reported as DL-0018 did (pieces over r²/2); since 2026-12-19 it is not (the
warning is gone: the user sees in the toolpath and the simulation what was not cut). All that
stands (those, and the pieces and films not worth an entry) goes in `ClearingReport::uncut`, so
the levels under it keep their links and rapids clear of it.

**Smallest path radius (#332).** A user setting R, 0 by default (no limit: the paths above).
Above 0, the tool centre turns no tighter than R at depth:

- *Traces:* a step turns into the material by at most ds / max(r/4, R) and away from it by at
  most ds / R (60° unless less).
- *Wall pass:* the line along the walls is opened by R (shrunk by R and grown back), so its
  corners are arcs of R or wider; the run stops at a point the estimate of its turn (from the
  chords to the points a step away) finds under R, and at a corner sharper than a step allows.
  The material left in the corners is reported as other left material.
- *Leads:* entry arcs and lead-outs under R are not used (one of half the lead radius, or none).
- *Links at depth:* only turn-straight-turn ways of arcs of R or wider (`LevelLinks::turningWay`);
  no straight way with corners and no way round the material: where none fits the tool lifts.
  The short feed-over between traces stays down only when it turns no tighter than R, and a lift
  comes down behind the next start, so the tool arrives along it.
- *Traces, looking ahead:* a heading is taken only if the next three steps, turning back out of
  the material as fast as R allows, stay within the limit. Taking the deepest heading within the
  limit, a trace ran into the material faster than it could turn back out and ended.
- *At most r/2* (the maintainer's choice of four, 2026-12-19): the parameter's largest value
  with the tool (`ParamDef::toolMax`), and a larger one is refused, naming it and the limit,
  never cut down to it (ADR-0004). The helix keeps its own radius. On its last lap the
  engagement already reads about 50° of a 59° limit (in a hole little wider than the tool the
  wall wraps round it), and spiralling out from there needs turns tighter than the lap: with R
  near the tool's radius (2.5 mm with a 6 mm tool) no trace could leave the helix, and the closed
  area was left. A helix 1.5 R wide did not help. Up to r/2 the closed scenarios clear.

**The user's settings** (#333 to #336). Four of the fixed numbers above are the operation's
parameters, each defaulting to the number it replaces, so the default cuts as before:

- **Load limit** (`load_limit`, #440): the width w of a straight cut at the limit, the
  preset's radial depth while unset, at most the tool's diameter. It is the stepover the
  limit θ\* = arccos(1 − w / r) comes from, still held 1° under it, and the grid's cell is a
  twelfth of it. The operation shows it with its angle, **Largest engagement**
  (`max_engagement`); typing either stores the width, so the angle follows a new tool's
  diameter while the width stays. An angle stored alone (older files, opened before #440, or an
  edit that sets only it) is read as its width r (1 − cos θ), the same limit. No feed changes
  with it (ADR-0004).
- **Pass along walls** (`wall_pass`, on): off, the pass along the walls is not made. The rim of
  two cells at the walls, which the pass would take and is otherwise counted as taken, is then
  tracked like the rest of the material: what the traces leave of it is reported as left, with
  no size threshold beyond the smallest piece, and goes in `uncut` for the levels under it.
- **Ignore pieces smaller than** (`min_piece_area`, 0.3 mm²): the smallest piece entered and the
  least a start or a slice must take.
- **Smallest helix radius** (`min_helix_radius`, 0.3 r, taken from the tool while unset): the
  smallest a closed area's helix or ramp shrinks to.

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
within reach": ten scenarios (an L-shaped boss, a round boss half a millimetre from the stock's
side, a square pocket, a closed slot 2.1 D wide, a pocket round an island, a star with sharp
corners, a boss filling the stock with thin bands, a triangular pocket with acute corners, two
bosses 1.6 D apart, the same 1.3 D apart), each roughed and replayed on an independent 0.05 mm
grid of the material a tool can touch at the level (the stock less the part as drawn, within the
tool's radius of a position clear of it). The replay reads the engagement of every feed move at
the level (after 2r from a helix or ramp, not after a link's feed down) on a ring 0.1 mm outside the tool: films thinner than
that touch the tool but are no radial depth (read 0.025 mm out, they added up to 10° at a narrow
gap), and stock the tool can never touch (behind the walls of an acute corner) is not on the
replay's grid (read on a ring outside the tool it added up to 15° along walls). Checked: the
largest engagement is within θ\* + 3° (the replay's own error), under a millimetre of feed is
over θ\* + 2°, and under 2 mm² of material that some allowed position reaches is left.

"The user's stay-down distance and retract type": the star roughed with a stay-down distance of
3 mm and of 60 mm; the short one lifts more and links less, no way at depth from one cut to the
next is longer than its limit, and with a full retract every lift goes over the retract height.
All within the limit with nothing left.

`[.benchmark]` (run by hand) prints the same measurements for every scenario (it compared the
traced clearing too while it was there; the comparisons below are from then);
`OCAM_BENCH_SVG=<dir>` draws each run (material, cuts, leads, links, what is left, samples
over the limit).

Measured with `[.benchmark]` (Ø6 flat end mill, the levels at z = 5 replayed as above; the
estimate takes the feeds as set and rapids at 10 m/min). Traced is the default clearing (DL-0018,
DL-0031, as of main's 3D roughing rework of 2026-11-29: loops parallel to the part, films dropped,
tangent links), constant this one:

| Scenario (limit) | Largest | Over limit + 2° | Left [mm²] | Lifts | Estimate [s] |
|---|---|---|---|---|---|
| L boss (60.0°) | 71.5° / 59.5° | 19.7 / 0 mm | 0 / 0 | 19 / 17 | 125.9 / 97.8 |
| Round boss by the side (60.0°) | 74° / 59.5° | 8.4 / 0 mm | 0 / 0 | 59 / 51 | 277.6 / 212.4 |
| Square pocket (60.0°) | 79.5° / 60° | 29.7 / 0 mm | 0 / 0 | 3 / 7 | 104.8 / 100.1 |
| Closed slot 2.1 D (66.4°) | 75° / 65.5° | 11.4 / 0 mm | 0 / 0 | 3 / 5 | 108.8 / 98.4 |
| Pocket round an island (60.0°) | 67° / 60° | 55.9 / 0 mm | 107.4 / 0 | 4 / 6 | 120.4 / 183.0 |
| Star (60.0°) | 74.5° / 59.5° | 72.7 / 0 mm | 0 / 0 | 71 / 24 | 259.1 / 166.2 |
| Boss filling the stock (78.5°) | 76° / 76.5° | 0 / 0 mm | 0 / 0 | 3 / 3 | 36.7 / 28.3 |
| Triangular pocket (60.0°) | 66.5° / 59° | 27.4 / 0 mm | 6.7 / 0 | 7 / 8 | 92.4 / 92.7 |
| Two bosses 1.6 D apart (66.4°) | 92.5° / 65° | 22.5 / 0 mm | 0 / 0 | 8 / 11 | 126.2 / 119.4 |
| Two bosses 1.3 D apart (66.4°) | 98° / 67° | 23.8 / 0 mm | 0 / 0 | 35 / 13 | 164.5 / 144.1 |

(The replay now reads the moves after a link's feed down like any other, and times arcs and
helix turns along their length: the closed areas' estimates rose by the helix's.)

Where this clearing takes longer it is mostly doing what the traced one does not: the island's
ring is taken in slices across it instead of overloading the tool or leaving 107 mm², the closed
areas' corners come in under the limit. Where the traced one lifted between slices of a narrow
gap, this one links at depth.

The maintainer's titanium test part (114 × 54 × 36 mm, Ø12.7 flat end mill, 10% stepover, 12 mm
step down, 0.3 mm allowances, flat and fine levels off, a box 2 mm over the part: not the
maintainer's own project settings; a scratch harness reading the STEP with OpenCASCADE 7.6 and
replaying each level on a 0.1 mm height map of the part, which does not model the levels' shared
columns, so its idle lengths are not meaningful), after main's rework: traced 47.5° largest
against the 36.9° limit, 675 mm over the limit plus 2° (all at the top level), 964 mm² within
reach left (it warns of 989 mm²), 128 lifts, 1291 s, 226 s to generate; constant 36.5°, nothing
over, 72 mm² in pieces under the entry threshold (no warning), 200 lifts, 1741 s, 17 s to
generate.

The same part at the maintainer's benchmark settings (Ø12.7 flat end mill, 50% stepover, 110 in/min
cutting feed, 31.75 mm step down to 19.05 mm below the part's top, 0.508 mm allowances, a 4° helix,
flat levels on; lead feed as the cutting feed, ramp at half and plunge at a quarter of it, and
rapids at 10 m/min, which are this harness's assumptions; box stock flush with the part's sides and
1 mm over its top), in a second scratch harness that cuts a 0.1 mm height map of the stock with
every move in order and reads the engagement of every feed move on the stock as it stands (so the
levels' shared columns, the links and the entries are all in it), timing each move by its class.
The par given for the part is 80 s:

| | Traced | Constant |
|---|---|---|
| Time | 92.7 s | 71.2 s |
| Cutting / ways at depth / leads | 39.9 / 10.4 / 1.4 s | 32.1 / 15.0 / 3.7 s |
| Ramp / plunge / rapid | 13.7 / 19.7 / 7.6 s | 13.7 / 0.8 / 5.8 s |
| Feed plunges over 2 mm | 11 (229 mm, 19.6 s) | 0 |
| Full retracts / hops | 12 / 2 | 11 / 0 |
| Largest engagement (limit 90°) | 180.5° | 89.5° |
| Feed over the limit + 2° | 56.3 mm | 0 mm |
| Left over what the tool reaches | 3 mm³ | 51 mm³ (hairlines on 3 mm²) |

At a 12.7 mm step down: traced 136.2 s, constant 113.4 s. At a quarter of the diameter stepover
(limit 60°): constant 111.1 s, 59° at most, nothing over. At a tenth of the diameter stepover
(limit 36.9°): traced 295.9 s, constant 252.3 s with 0.8 mm of feed over the limit plus 2° (43°
at most, on links grazing a corner) and 427 mm³ left on 23 mm², all of it crescents up to 0.4 mm
thick in the sharp inside corners of the pocket's wall (below).

**Performance.** Profiled by sampling stacks. In order of what they took:

1. The remaining material's outline, simplified after each trace (above): the island scenario
   from 264 s to 6 s, the titanium part from 13 min to 44 s.
2. The engagement read from a table of the ring's points (no sines and cosines per sample), with
   the grid's lookup inlined, and the ring round a step's start read once for all the headings
   tried there (each heading's front half is then a difference of sums): the scenarios from
   2–8 s to 1–5 s.
3. The helix's place in a closed area found on a rough outline (14 offsets at 0.05 mm instead of
   24 of the exact area): the titanium part from 60 s to 24 s.

The scenarios now take 1–5 s each (the traced clearing 2–90 s).

## Known limitations

- Experimental: not the default, no document-level tests yet, the patent gate is open.
- The bound is held on the grid; the replay (a different grid) reads up to about a degree more
  than the grid held at single points (with the limit held 1° under θ\*, the scenarios' worst is
  θ\* + 0.1°). Before the engagement grid kept the cells a cut's disk does not take whole, the
  slices across the 1.3 D gap read 69° to 69.5° against a 66.4° limit, and the rounding of
  macOS's arm64 build (fused multiply-adds) moved the worst over the test's 3°.
- The material's polygons are still recomputed whole after each trace; a ring-shaped pocket or
  a narrow gap is taken in hundreds of slices. Local updates (only near the last trace) would be
  the next step if generation time matters again.
- An open front that ends against the part on both sides (a boss next to the stock's side, the
  ring round it cut through early) is a U: climbing never turns back, so each pass ends at one
  arm and the next starts at the other, with a lift between them when they are further apart than
  a link.
- Thin bands at walls left between the last loop round a boss and the wall are taken by
  separate traces in the other direction (climbing keeps the material on the right, so the band
  at the wall is on the wrong side of the loops round the boss).
- Fine levels and rest roughing use the same engine but have not been measured.
- A sharp inside corner of the area (the tool touching the part on both sides) is not finished at
  small stepovers: at the corner the tool's arc of contact is the angle between the two walls'
  normals however thin the cut, so under a limit below that the wall pass stops short and a
  crescent stands (0.4 mm at a 37° limit on the titanium part). The traced clearing has the same
  place over its limit instead. It is left for the finish.
- The passes all go one way, so each is followed by a way back across what was cleared (a fifth
  of the time on the titanium part at 50% stepover, more at small ones). Those that cut nothing
  run at the cutting preset's **Link feed** (#331), a feed the user sets (ADR-0004); a way that
  cuts (a feed over a step or two from where the last cut ended, the way over from where a
  lifted tool came down when it cuts) keeps the cutting feed. A file saved before the Link feed
  existed has none: it reads 0, and 3D roughing refuses to generate until the user sets it (the
  maintainer's decision; no value is filled in for them).
- A sharp inside corner is a limit of the geometry, not of the method: in a corner of radius R
  a tool of radius r taking a radial depth a is engaged over
  acos(((R − a)² − (R − r)² − r²) / (2 r (R − r))), which for the titanium part's 0.26" corners
  and its 1/2" tool reaches 37° at a = 0.05 mm and 90° at 0.25 mm; with the 0.02" allowance the
  wall there is tighter than the tool, and the tool touches both sides.
- The simulation's timeline (`toolpath::moveDurations`) still takes rapids at the default rate;
  the estimate shown with an operation and the command line's listing take the machine's
  (`document::machineLimitsFor`).
