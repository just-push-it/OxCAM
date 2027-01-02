# DL-0093: Constant-engagement clearing

- **Status:** implemented; the only clearing of the 3D roughing operation (`zlevel_rough`).
  It was first an experimental, opt-in choice (`clearing_method` = `constant_engagement`)
  beside the traced passes of DL-0018 and the medial circles of DL-0031; on the maintainer's
  decision (2026-11-30) it replaced both, their code and parameters (`clearing_method`,
  `open_areas`, `link_lift`) removed. Projects that kept those parameters load without them.
  Its passes came out wavy, so on the maintainer's decision (2027-01-01, Issue 653) its tracing was
  written anew. The method is the same; how the tool follows it is not. "What made the passes
  wavy" has the causes and "Tried and dropped" what the first tracing did.
- **Module:** libs/strategies, src (`clearLevelEngagement`). `EngagementClearing.cpp` decides
  which cuts clear a level and in what order, `MaterialTracer` traces them, `LevelCutter` writes
  them and the moves into, out of and between them, `LevelStock` keeps what stands and where the
  walls are (on `DepthField`), and `TangentPath` has the arcs.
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
4. as little time as possible is spent not cutting (links, lifts, entries);
5. the passes are smooth: every arc and straight of a cut leaves the last one tangent to it, along
   a straight side they are straight, and round a round boss they are round (Issue 653).

No feed or speed is changed (ADR-0004): engagement is controlled by the path's shape only.

The entry into a closed area is the exception to 1: a helix or a ramp into solid stock cuts on
all of the tool's front whatever its path (as in DL-0018 and DL-0031), at the ramp feed the user
set for it and at the ramp angle's axial depth; the limit holds from its end. After a plunge into
solid stock no cut is within the limit, so none is made (Closed areas, below).

## What made the passes wavy (Issue 653)

The first tracing took steps a tenth of the tool's radius long. For each it chose a heading, from
the engagement read on a grid of cells that are material or not. On an 80 × 60 mm plate with two
round bosses, one of them tapered, roughed with a 6 mm end mill at the default settings, its long
passes lay 0.1 mm off a straight line over 45 mm (median; 0.38 mm at worst), and the first pass
round the tapered boss at a fine step was 0.12 mm out of round, in short straights with corners
between them. Changing one thing at a time showed two causes:

| 6 mm end mill | Long passes off straight, median | First ring of a fine step out of round |
|---|---|---|
| The first tracing | 0.0986 mm | 0.12 mm |
| its 1.5° rule off | 0.0016 mm | 0.12 mm |
| the walls read as an exact line | 0.0975 mm | 0.014 mm |
| both | 0.0015 mm | 0.008 mm |

- **The long passes:** to hide the jitter of headings chosen on cells, a step went straight on
  while its new heading was within 1.5° of the last. The path became straight pieces with kinks
  between them, the next pass followed the edge that left, and the waves grew from pass to pass.
- **The rings along a wall:** where what stands at a wall is thinner than the limit allows, the
  wall decides the path, and it was read on the cells too. The tool went along their steps.
- **Leads and tight curves** came out as short straights. `geom2d::fitArcs` refuses an arc whose
  points lie further apart than its tolerance allows ([DL-0010](0010-arc-fitting.md)), and these
  points were a whole step apart.

The innermost long passes bend toward the bosses by about 1 mm. That is no error and stays with
every tracing: the rounding the stock's corners get works its way in from pass to pass.

## Approach

**The feed-direction field.** For a tool at P with material on its cutting side (the right when
climbing), the engagement is fixed by where the tool's circle enters the material: the arc from
the newly cut wall (beside the tool, at 90° to the feed) to the point C where the circle leaves
the material. For engagement θ\*, the feed direction is PC turned by 90° − θ\* (Jacsó et al.
2019). Followed step by step, this field hugs the material at constant engagement; its
streamlines converge on the constant-engagement path whatever the start, and the same rule gives
the lead-in and the transitions (ibid.). Where the material's edge is smooth so are the
streamlines. What follows is a way to follow them in steps that are arcs.

**The stock, kept as a depth.** The field is not solved analytically, because the material between
passes is not one contour: corners left behind, junctions with walls and several pieces at once are
common. The material is kept on a grid and cut as the tool moves, in the manner of pixel-based
engagement control (Dumitrache & Borangiu 2012). But a node of the grid does not say whether it is
material. It holds how deep in the material it lies, its distance to the edge, negative outside
(`DepthField`; kept to ten cells either side of the edge), and between the nodes the depth is read
by bilinear interpolation. So the edge lies where it is and not where a cell's centre puts it: a
straight edge exactly, one of radius R to cell² / 8R (0.0004 mm at a radius of 3 mm), a sharp corner
rounded by a fraction of a cell. A cut from a to b takes each node near it down to its distance from
the line ab less the tool's radius, where that is less than what it held; an arc is cut as straights
every 6° of its turn.

The cell is the clearing's (r/32, at most 0.15 mm, DL-0018) or a twelfth of the width of a straight
cut at the limit where that is smaller, and never under 0.03 mm: at a tenth of the diameter the limit
is 37°, and a cell of the default size was 5° of it. The field holds all the material a tool position
can touch, up to the part's allowance. (The first grid took the material less the forbidden area
shrunk by r less two cells, as DL-0018 does. In an acute corner of a pocket that closes the corner,
the stock in it counted as part, and the tool met it at 89° where the grid read 58°.)

**How the load is read.** On the tool's own edge: its front half, facing the motion, in samples one
and a half cells apart, with the place where stock starts found between two samples by
interpolation. A trace is held to how far round from its cutting side the stock is met
(`LevelStock::farthest`), not to the sum of the contact. Climbing, the engaged arc starts beside the
tool at the finished wall and runs forward from there, so stock past the limit's angle, ahead or on
the far side, means the tool is crossing it or cutting conventionally. Measured by the sum, a band
narrower than the tool never brought the engagement to the limit: on the maintainer's titanium part
(1/2" end mill, half its diameter stepover) the level over the rim's top face was cut in small
circles all along it, the tool turning across the band and back again. Now it is one pass along it.

Stock is read a fifth of a cell deeper than the field has it, because the tip of a sliver between
the nodes reads short; films under 0.01 mm do not count. The limit is θ\* − 1° (a quarter of θ\*
where that is less) for what the grid rounds.

**Each step is an arc** (`MaterialTracer`), a tenth of the tool's radius long (at least a cell, at
most 1 mm) and tangent to the last. What is chosen is how much it turns: as far into the material as
it may. A turn may be taken where

1. the tool keeps inside the walls' line all along the step;
2. the load stays within the limit, read at every quarter of the step (every 10° of a tight one),
   facing as the tool does there;
3. from the step's end the tool could still turn out of the material, at 1.15 times the tightest
   radius it may turn, until it faces 90° away: keeping to 2 all the way, and to 1 until it is clear
   of the material and free to turn off the wall.

The turns are tried from the deepest down, and the place between the last one refused and the first
one allowed is found by bisection. Where the load is all that limits it, that is the field's
direction, so the path curves as the material's edge does and has no kinks to pass on to the next
one. Without 3 a trace taking the deepest turn within the limit ran into the material faster than it
could turn back out, and ended there.

**At a wall** (the edge of the allowed area) the line the tool keeps to is a depth field too, made
from outlines whose arcs are found again, so round a boss it is round. Coming up to it, the tool
turns onto it by the arc that ends on the line facing along it, no tighter than 0.9 times its
tightest radius, and then goes along it, taking what stands there as long as that is within the
limit. The traces keep half a cell further in than the last pass along the walls, so that pass is the
last cut at every wall.

**The tightest turn** is a quarter of the tool's radius, either way. When no start is left that a
trace could take, what still stands (in narrow places and inside corners) is tried once more at an
eighth. Neither goes under the user's Smallest path radius.

**Where a trace ends:** where a step would cut nothing (the material is done there: past its end, or
round its last tip), where it has gone a tool's diameter through other levels' stock without taking
any of its own, or where no step may be taken (a dead end: a corner of material against a wall).
Before giving up at a dead end it turns on the spot, out of the material, by as little as lets it go
on and 60° at most; never under a smallest path radius. What follows its last cut is dropped.

Everything else follows from the field:

- Around a boss or in a pocket the tool spirals round the remaining material without leaving it
  (outside in from the air, inside out from a helix), at θ\* except where there is less to take.
- Round a convex tip of material the tool turns at its tightest and wraps it.
- A corner of material that ends traces at a dead end is taken in passes parallel to its front,
  each from the front's start at one wall to the other, with a link back through the cleared area
  between them: the trochoidal picture, without trochoids being planned.

**The path as written** (`tangentArcs`). The places a trace went through, each with the tool's
heading there, are written as pairs of arcs tangent to each other and to the headings at both ends
(biarcs, Bolton 1975). Each pair is as long as all the places between its ends lie within twice the
chord tolerance of it and 0.3° of its direction (1.5° along a wall, whose line comes from an offset's
polygon). An arc as good as straight is written as a straight. The program's path is the traced one,
so its engagement is too: nothing is smoothed after it was checked.

**Leads and links.** Each cut is entered along a quarter arc tangent to it from the cleared
side and left along one turning off to the cleared side (at the lead feed), both of the operation's
lead radius (`lead_radius`, 1.27 mm by default; 0: none). Where that does not fit, the way in is tried
at three quarters and half of it and the way out at half. The arc into a trace cuts nothing; every
other is held to the limit like any step. A link at depth is given the tool's heading at the end of
the lead-out and the entry's direction, so `LevelLinks` turns it tangent out of the one and into the
other where that is clear (an arc, a straight and an arc). With leads of a tool radius the turns of a
link wound into loops between a lead-out and the next entry arc; at 1.27 mm they do not. A trace that
ends against a wall with no room for an arc off it goes on along the wall for up to a tool radius, as
the pass along the walls runs, and leads out from there.

**Entries (roll-in).** A trace starts on a front (below) at a tool position just clear of the
material, heading along the front with the material on the cutting side: the initial condition of
Jacsó et al., from which the field rolls the tool into the cut. Where the tool could not get out
again facing so (3 above), it starts turned out of the material by as many steps of 10° as that
takes. What a trace covers before it first cuts is still the way in, at the lead feed.

**Starts.** After each trace the remaining material is recomputed (polygons less the trace's sweep,
at 0.01 mm, the outline then simplified to 0.005 mm: kept exact, it gained the vertices of every
trace's sweep, and the polygon operations on all of it each round were nearly all the generation
time, 4 min for the island scenario). The material worth an entry is what an allowed position
reaches, less films under two cells within six cells of the edge of what the tool reaches (the
in-process stock's resolution at the allowance; a film further in is the web two cuts meeting leave
between them, standing the level's full height, and counts) and pieces under 0.3 mm² (at r²/20 the
crescents a thin cut leaves between passes on a face stood). Its fronts are the loops of tool centres
just clear of it (offset by r and three cells, or 0.08 r where that is less, from an outline
simplified to 0.02 mm: the exact outline, with a bump at every step of every trace, made this offset
most of the generation time), inside the area, in the cutting direction, checked clear on the cells.
A closed front may be started anywhere on it; an open one (a front that runs into a wall) at its
start, so the trace runs the whole front and meets any dead end last (taking the nearest point of an
open front restarted next to the dead end again and again). The start quickest to get to, at depth or
by a lift (below), goes first.

A start is tried on the stock first and undone: one whose trace would take under 0.3 mm² costs no
move, and neither it nor one within a quarter of the tool's radius of it is tried again until a later
cut changes the material within two radii of it (#381). (At a wedge against a wall each entry took
less than the one before: 447 cells, 291, 134, 79, 22, 10, 7, 4, 1, each with its link and lead-in;
what is left there is the wall pass's.)

**Walls.** After the traces, a last pass runs along the edge of the area (at the allowance) wherever
material stands within the tool's reach of it: the films and the wedges the traces leave at the
walls, taken in one contour with a lead in and out, round the outside corners and into the inside
ones as far as the tool goes. Its line runs a cell inside the area's edge, so each of its points lies
in a cell the links' grid of the area holds (on the edge itself a point's cell could read as outside,
and the move to it lifted and fed down the level's depth). The stretches with material are widened by
a tool radius each way for the way in and out, and a gap between two of them is run through along the
wall when that is no longer than the longest stay-down; pieces run apart each need their own entry and
link, and in a pocket the way across from one to the next went over the retract height (37 full
retracts on the titanium part to 18).

Each step is held to the limit by the sum of the contact in the tool's front half, not by how far
round it reaches: the pass's way is given, and what stands ahead of it past a bend is its to take. At
a bend of the wall the tool turns on the spot, so the load is read facing both ways there (facing the
way in alone, a wedge in a corner of a pocket read 74° and cut 97°). Where more stands ahead than the
pass may take, a slice of it is traced off from there by the traces' own rule, and the pass comes in
again where it stopped. A slice that would take under 0.3 mm² is not cut: the pass stops there with a
lead-out and goes on past it. The pass costs time: on the titanium part the estimate went from 393 s
to 547 s, a contour round every wall at every level. It can be turned off (below).

**Travel: the user's stay-down distance.** Getting from one cut to the next is a way at depth
cutting nothing (`LevelLinks`: straight, or an arc, a straight and an arc, or round what stands in
the way) at the link feed when it is no longer than the operation's **longest stay-down**
(`max_stay_down`, 20 mm unless set; 0: every link lifts), else a lift. The tangent way (arc,
straight, arc) is held to it too, not only the straight distance. The same limit bounds a cutting
link (below), a start under material above the level, and a gap the wall pass runs through instead of
lifting. (#74; before, the limit was weighed on time, hidden from the user; the parameter replaced it
on the maintainer's request.) The **retract type** (`retract_type`) chooses how high a lift goes:
`minimum`, the lowest that is safe (DL-0018's cases 2 to 4: just off the floor, the approach height,
over the retract height); `full`, always over the retract height. The candidates for the next start
are ranked on time, a way at depth (where it is within the stay-down distance) against a lift at the
machine's rapid rate where the setup has one (`Context::rapidRate`; the toolpath's cache key holds it
for this clearing only), else the time estimate's default (10 m/min): it only orders the starts.
Nothing here changes a feed (ADR-0004).

- A move of up to two steps is fed directly (the next cut starting where the last ended read as
  a lift: the tool touches the stock there, so no way is clear).
- A short way through material that is within the limit is cut (a cutting link, at the cutting feed)
  instead of lifting over it.
- A lift comes down at rapid at the nearest point clear of the stock for a rapid, with a clear or
  within-limit way from there to the entry at depth, and only the feed clearance is fed: coming
  down on the entry itself, next to the material, was fed from the top of the stock (11 feed
  plunges of the level's depth on the titanium part, 20 s of 93 s).
- Within a level, the pieces of the area are taken nearest first from where the tool is (they
  were taken in the order the area's polygons came in).

Links, lifts and places to start are judged on a second grid, of cells that are material or not
(DL-0018's): all they ask is whether the tool would cut there at all. A cut clears on it only the
cells its disk takes whole, so it errs toward too much.

**Closed areas** (no tool centre clear of the material): a helix (or a ramp on a circle) at the
point of the area furthest from its edge, of the helix radius (0.8 r by default) or the room
there less a cell; the trace starts at the helix's end, along it, and spirals out. Where no helix
of the smallest helix radius (0.3 r unless set) fits, the area is left, without a message (as
DL-0018). So it is with Entry at Plunge, whatever the size of the tool: a plunge that no cut can
follow would only mark the floor. It was made until 2027-01-01, when the maintainer had it left out.

An area can also be closed though the tool gets down beside the material: in a hole or a slot cut
before, hardly wider than the tool, it cannot turn tightly enough to keep within a light limit. It gets
the same entry at the same point, but only where at least a quarter of the circle round the helix's lap
lies in stock: slivers that no trace could start on, round an area clear in its middle, are not worth a
helix. (At first the whole disk had to be stock. The drilled hole is in it, so the pocket was left whole,
or the helix went in on a lower level only, where the tool just missed fitting beside the material, and
that level was cut through what the ones above it had left: 9.7 mm deep at a step down of 5 mm. With half
of the circle asked for, a slot or several holes beside the middle still kept the helix out of some: 35 to
49 % of it was stock there.)

**What other levels leave.** A level is told of the stock at its height that is not its own to cut:
what a deeper level that runs later takes, and what an earlier one could not (the plug in a gap
hardly wider than the tool). The load is read on all of it, but only the level's own draws the tool
on or counts as taken (`LevelClearing::others`). The first tracing was not told: on the plate of Issue 653
a 10 mm mill was led through the plug between the bosses at 114° and plunged into it. What the levels
above could not take over this level's column stands to the top of the stock, so the hops at the
approach height keep out of it, and a lift to a place beside it comes down at rapid only to above the
stock (`LevelClearing::tall`).

**What a level leaves goes to the next one up** (`leftAgainst` in `zLevelRough`). Levels take their
material deepest first, and some of it has to stay: a band on a sloped wall that is thinner than two
cells, a plug the tool has no room beside. The next level up whose own material stands against such stock
takes the two together, from a start clear of both. It has more room there than the level under it
had: its own material is beside the tool, and the wall further off. Two conditions: its own material
there must be worth an entry, and the stock must not stand over its column too, which would be deeper than
a step down. What it still leaves goes on up. What a level cuts of the stock of others is recorded as gone
(`ClearingReport::others`).

Without this the wedge one fine step left stood in front of the next step's band and refused every
start there, a start having to be clear of all stock. A 6 mm mill left 6 mm of stock on the side of a
dome that its fine steps are there to take down to half a millimetre, and fins stood beside the plug
between two bosses. The first tracing got those places by driving through stock it was not told of.

The stock handed up is taken a cell past what is on record as standing, for the film a level's pass along
a wall leaves there (see the limitations). Without it the tool met 41° where the limit was 37° in the
corners of a pocket with sloped walls. Between two bosses its cuts ended on that film one after the
other, each with a lift: 134 lifts where it now takes 67.

**End.** The level ends when no material worth an entry is left, or no start is left. What is
left within reach was reported as DL-0018 did (pieces over r²/2); since 2026-12-19 it is not (the
warning is gone: the user sees in the toolpath and the simulation what was not cut). All that
stands (those, and the pieces and films not worth an entry) goes in `ClearingReport::uncut`, so
the levels under it keep their links and rapids clear of it and count it in their load.

**Smallest path radius (#332).** A user setting R, 0 by default (no limit: the paths above).
Above 0, the tool centre turns no tighter than R at depth:

- *Traces:* R is the tightest turn where it is over a quarter of the tool's radius, landing on a wall
  included. The second try, at an eighth, is left out where R is over that, and the tool never turns
  on the spot.
- *Wall pass:* the line along the walls is opened by R (shrunk by R and grown back), so its
  inside corners are arcs of R or wider, and the run stops before a place that turns tighter and at
  a corner. The material left in the corners is reported as other left material.
- *Leads:* entry arcs and lead-outs under R are not used (a smaller share of the lead radius, or
  none).
- *Links at depth:* only turn-straight-turn ways of arcs of R or wider (`LevelLinks::turningWay`);
  no straight way with corners and no way round the material: where none fits the tool lifts.
  The short feed-over between traces stays down only when it turns no tighter than R, and a lift
  comes down behind the next start, so the tool arrives along it.
- *At most r/2* (the maintainer's choice of four, 2026-12-19): the parameter's largest value
  with the tool (`ParamDef::toolMax`), and a larger one is refused, naming it and the limit,
  never cut down to it (ADR-0004). The helix keeps its own radius. On its last lap the
  engagement already reads about 50° of a 59° limit (in a hole little wider than the tool the
  wall wraps round it), and spiralling out from there needs turns tighter than the lap: with R
  near the tool's radius (2.5 mm with a 6 mm tool) no trace could leave the helix, and the closed
  area was left. A helix 1.5 R wide did not help. Up to r/2 the closed scenarios clear.

**The user's settings** (#333 to #336). Four of the fixed numbers above are the operation's
parameters, each defaulting to the number it replaces, so the default cuts as without them:

- **Load limit** (`load_limit`, #440): the width w of a straight cut at the limit, the
  preset's radial depth while unset, at most the tool's diameter. It is the stepover the
  limit θ\* = arccos(1 − w / r) comes from, still held 1° under it, and the grid's cell is at most a
  twelfth of it. The operation shows it with its angle, **Largest engagement**
  (`max_engagement`); typing either stores the width, so the angle follows a new tool's
  diameter while the width stays. An angle stored alone (older files, opened before #440, or an
  edit that sets only it) is read as its width r (1 − cos θ), the same limit. No feed changes
  with it (ADR-0004).
- **Pass along walls** (`wall_pass`, on): off, the pass along the walls is not made, and the traces
  go right up to its line. The rim of two cells at the walls, which the pass would take and is
  otherwise counted as taken, is then tracked like the rest of the material: what the traces leave
  of it is reported as left, with no size threshold beyond the smallest piece, and goes in `uncut`
  for the levels under it.
- **Smallest piece** (`min_piece_area`, 0.3 mm²): the smallest piece entered and the least a start or
  a slice must take.
- **Smallest helix radius** (`min_helix_radius`, 0.3 r, taken from the tool while unset): the
  smallest a closed area's helix or ramp shrinks to.

## Tried and dropped

By the first tracing (2026-11-29 to 2026-12-31):

- **Headings chosen on a grid of cells.** The engagement was read on a ring of points a cell outside
  the tool, half a degree apart, and a step took the heading furthest into the material that kept
  within the limit at both its ends. Six corrections made that hold on a replay, each for what a cell
  rounds: the ring a whole cell outside the tool and not half of one, a turning step's end read facing
  its end tangent, its quarter points read where the engagement changed fast, a margin worth a cell of
  travel, cells cleared only where the tool takes them whole, and the limit 1° under θ\*. On the depth
  field only the last is needed.
- **Smoothing a trace afterwards** and cutting it again: a point kept where its smoothed one was
  refused had been checked against the material as it stood when it was traced, and the square
  pocket's spiral cut 68° where the limit was 60°.
- **No planned entry.** The tool was put near the front and the trace's rule (and a steering mode
  toward the nearest material) found the material. It drew loops wherever the material was behind
  the tool or was only a speck, and needed rules for how long to look, which starts to give up on,
  and when to retry them.

For Issue 653:

- **Mending the first tracing:** its 1.5° rule off and the walls read as an exact line. That gives
  straight passes and round rings on a part that sits square. Turned on the grid its passes had small
  waves again, the 6 mm program kept 1,860 corners of over 2°, and in a gap the load went over the
  limit as before (106° of 78.5° with a 10 mm end mill on the plate).
- **Passes as offsets** of the edge the last one left (DL-0018) are smooth by nature but cannot hold
  the limit: 139° where it was 83° (DL-0018).
- **Telling the levels below of the film** a level's last pass leaves on the walls. It works, but it
  changes what was approved: see the limitations.
- **Only a second try for a band left without a start**, taking along the stock that bars it. It brought
  the fine steps back on a dome. Between two bosses the plug and the fins beside it stayed, because
  the bands there did have starts, at their far ends.
- **Handing up everything a level leaves**, whether or not the next level has material worth a cut of its
  own there. That leaves the least stock of all, but then every fine step works at the plug in a gap
  again: on the plate of Issue 653 the 10 mm mill took 10 % longer and a 20 mm one 23 %.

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
- K.M. Bolton, "Biarc curves", *Computer-Aided Design* 7(2) (1975) 89–92.
  doi:10.1016/0010-4485(75)90086-X (two arcs tangent to each other between two points with given
  directions).

The depth field (the distance to an edge kept at grid nodes and read between them by bilinear
interpolation) is textbook numerics and has no source of its own.

## Deviations from sources

- Jacsó et al. integrate the field against an analytic contour (the previous pass's exit points
  splined). Here it is solved against the real in-process material, as a search for the step's turn,
  because the material between passes is not one contour (above) and an analytic boundary would be
  wrong where it is not. The search costs more per step and makes the limit a hard bound.
- Jacsó et al. state that a concave contour tighter than r − ae, or a gap narrower than the
  tool, cannot be followed at constant engagement. Here those places end the trace (dead end)
  and the material is taken from its front by later traces at or below θ\*; the engagement
  there is below θ\* rather than above it.
- Ibaraki's backward modification (shaping the pass before the last so the last one is at
  constant engagement) is not used: roughing leaves an allowance, and the passes into corners
  above reach the walls.
- The papers' paths are smooth because their contours are. Stock has corners, and at the tip of one
  the field turns on the spot, so here a trace has a tightest turn.

## Correctness and tests

**The replay** (`tests/support/CutterReplay`) checks a finished toolpath without any of the planner's
code or a grid. A point of the stock is gone once the tool's centre has passed within its radius of
it, on the straights and arcs as they are written. Every 0.1 mm of a feed move the front half of the
tool's own edge is read, facing as the move does there, to a thirtieth of a degree; a film of
0.02 mm or less beside the tool is not counted. It reads the whole toolpath but for the entry into
solid stock (the helix or ramp, with the flat turn that ends it), and lists the rapids that go through
stock, the plunges that end in it and the cuts deeper than the step down. (The tests' first replay read a
ring 0.1 mm outside the tool on a 0.05 mm grid, facing along chords. It read a few degrees high, and was
allowed 3°.)

- **`EngagementClearingTest.cpp`**, "constant-engagement clearing: never over the limit, nothing left
  within reach": ten shapes (an L-shaped boss, a round boss half a millimetre from the stock's
  side, a square pocket, a closed slot 2.1 D wide, a pocket round an island, a star with sharp
  corners, a boss filling the stock with thin bands, a triangular pocket with acute corners, two
  bosses 1.6 D apart, the same 1.3 D apart). Checked: the largest engagement is within θ\* + 2°, under
  half a millimetre of feed is over θ\* at all, no rapid or plunge goes into stock, and under 2 mm² of
  material that some allowed position reaches is left. The same limits hold in the cases for Both,
  conventional, a largest engagement of 40°, the pass along the walls off, and the smallest path
  radius, where the tightest turn is checked too: on the sides of a part, and past a corner of a
  machining boundary.
- "The user's stay-down distance and retract type": the star roughed with a stay-down distance of
  3 mm and of 60 mm; the short one lifts more and links less, no way at depth from one cut to the
  next is longer than its limit, and with a full retract every lift goes over the retract height.
- **`SmoothRoughingTest.cpp`**: the plate with two bosses of Issue 653, with a 6 mm and a 10 mm end mill.
  The passes along its straight sides are laid against a straightedge (hollows under 0.01 mm), the
  passes round the tapered boss at the fine steps against a circle (within 0.015 mm), and no cut has a
  corner of over 2°, but for the 10 mm mill between the bosses, where it has next to no room. The same
  part also checks the load, rapids, plunges and depth of cut over all its levels, with the stock a 10 mm
  mill leaves in the gap. Today's 0.0033 mm, 0.0086 mm and no corners (6 mm) were 0.20 mm, 0.12 mm and
  2,515 corners with the first tracing. A dome in fine steps of 0.5 mm, and one 4.9 mm from a post in
  steps of 1 mm, keep no stock taller than two steps and 0.6 mm on their sides (1.3 and 1.75 mm; 6 mm
  and more before levels handed up what they left). In a pocket with a rounded floor, cut with Smallest
  piece at 5 mm², the load keeps to the limit beside the wedges left in its corners, one of which was
  lost from the record (`dropSpecks`).
- **`ClearingTest.cpp`**, "into a closed pocket by its entry, or by a hole drilled there": with Entry at
  Plunge a closed pocket gets no move and no message. Down a 9 mm hole a 6 mm mill clears it whatever the
  entry. In a 6.9 mm hole or a 6.6 mm slot, where no cut can start at a light load, the helix takes it
  into the stock. With a 6.5 mm hole and two steps down, the first is cut before the second starts.
- **`LevelTracingTest.cpp`**: the depth field, the arcs and the stock's load on cases worked out by
  hand. **`CutterReplayTest.cpp`**: the replay itself, on cuts of a known load.

`[.benchmark]` (run by hand) prints the same measurements for the ten shapes, and
`OCAM_BENCH_SVG=<dir>` draws each run (material, cuts, leads, links, what is left, places over the
limit).

## Measured

All by the replay above, on both tracings. Times are estimates with the feeds as set and rapids at
10 m/min.

The plate of Issue 653 (two bosses, one tapered, 1 mm of stock round it, default settings, limit 78.5°):

| | 6 mm, first | 6 mm, now | 10 mm, first | 10 mm, now |
|---|---|---|---|---|
| Hollows in the long passes, median / worst | 0.099 / 0.378 mm | 0.000 / 0.005 mm | 0.048 / 0.140 mm | 0.000 / 0.000 mm |
| Corners over 2° | 4,300 | 0 | 1,576 | 32 (in the gap) |
| Rings at the fine steps, out of round | 0.11 to 0.125 mm | 0.007 to 0.009 mm | none whole | 0.009 to 0.010 mm |
| Largest engagement | 77.5° | 78.0° | 114.0° | 77.5° |
| Lifts | 40 | 38 | 21 | 25 |
| Time | 735 s | 700 s | 322 s | 319 s |
| Left, against the first | | −0.4 mm³ | | −100 mm³ |

The ten shapes of `[.benchmark]` (Ø6 flat end mill; first / now):

| Shape (limit) | Largest | Lifts | Time [s] |
|---|---|---|---|
| L boss (60.0°) | 59.0° / 59.0° | 9 / 7 | 109.0 / 104.4 |
| Round boss by the side (60.0°) | 58.2° / 59.1° | 28 / 26 | 241.1 / 191.9 |
| Square pocket (60.0°) | 56.5° / 58.7° | 3 / 3 | 124.0 / 113.7 |
| Closed slot 2.1 D (66.4°) | 61.9° / 65.3° | 3 / 5 | 128.0 / 109.7 |
| Pocket round an island (60.0°) | 56.5° / 59.0° | 3 / 3 | 261.0 / 166.6 |
| Star (60.0°) | 58.7° / 59.3° | 5 / 6 | 187.6 / 176.8 |
| Boss filling the stock (78.5°) | 76.5° / 77.4° | 3 / 3 | 40.1 / 40.2 |
| Triangular pocket (60.0°) | 55.9° / 58.7° | 3 / 3 | 123.6 / 106.4 |
| Two bosses 1.6 D apart (66.4°) | 65.4° / 65.5° | 4 / 5 | 155.8 / 110.7 |
| Two bosses 1.3 D apart (66.4°) | 65.5° / 66.2° | 6 / 5 | 207.5 / 140.2 |

Nothing is over the limit and nothing within reach is left, by either. The time comes down because the
load now runs right up to the limit where the first tracing stayed 1° to 4° under it, so there are
fewer passes.

Further, each with both tracings:

- **Fourteen shapes** (those and a pocket with posts among them) under nineteen settings (turned on the
  grid, tools from 1 to 25 mm, limits of a tenth to three quarters of the diameter, each direction,
  no wall pass, smallest path radii, a set engagement; 265 runs): time 35,962 to 30,144 s, lifts
  2,222 to 1,547, left within reach 2,534 to 894 mm². The worst over the limit went from 7.0° to 1.1°,
  and the length more than 1° over it from 1.87 to 0.16 mm. Longer now: gaps of 1.3 D (57 to 81 s),
  which were given up on before, and a square pocket at half the diameter (50.8 to 55.1 s).
- **The plate with 36 tools and settings** (3 to 20 mm end mills, each setting of the operation changed
  in turn): time 16,540 to 15,589 s, lifts 1,746 to 1,436, and 2,109 mm³ less left. Beside the helix's
  last lap the first tracing went more than 1° over the limit in fourteen of them, up to 140° of 36.9°,
  plunged into stock in seventeen and sent rapids through it in two. Now none does, but for one plunge
  that touches a film (0.5 mm³). Worse now: eight take 1 to 9 % longer, most of all the 10 mm mill at
  fine steps of 0.5 mm (308 to 336 s, taking 252 mm³ more). Sixteen have more lifts, by 1 to 4 but for
  that one (15 to 27) and two with a 6 mm mill and a machining boundary (44 to 55, 55 to 64). Two leave
  more: 6.5 mm³ with a 20 mm mill and 3 mm³ with a 6 mm one without leads.
- **Twenty-eight sloped and rounded shapes** (domes, cones, rounded edges and pockets, one alone or two
  side by side, and what a bigger tool leaves on them) with 6, 10 and 16 mm end mills, limits of a tenth
  and four tenths of the diameter, fine steps of 0.5, 1 and 2 mm and steps down of 5 and 12 mm, 984 jobs:
  time 171,349 to 154,842 s, lifts 17,501 to 12,375, left 1,250,169 to 1,232,738 mm³, plunges into stock
  (over 0.2 mm in at the tool's edge) 260 to 0 and rapids through it 4 to 0. More than 1° over the limit:
  2,878 mm in 285 jobs, up to 143° over, to 4.7 mm in 22. Now 62 jobs take over 5 % longer, 17 of them 20
  to 56 %. Nearly all of those 17 have two bosses side by side, where the first tracing took many of the
  fine steps round one of them only. Thirteen leave over 2 mm³ more, 43 of 1,469 mm³ at worst.
- **Seven of those shapes with fifteen settings changed in turn** (420 jobs): time 99,189 to 83,547 s,
  lifts 14,338 to 8,449. Now 43 take over 5 % longer, 35 % at worst. Left 521,868 to 513,046 mm³,
  not counting the four with Entry at Plunge in a closed pocket, which is left whole; 604 mm³ more at
  worst, with Smallest piece at 5 mm² (the limitations have both).
- **1,300 pockets drawn at random, with one to four holes and slots in each** hardly wider than the tool,
  cut before the roughing (2.2 to 6 tool diameters wide, 6, 10 and 16 mm end mills, limits of a twentieth
  to four tenths of the diameter): 1,290 are cleared to 90 % or more, six to 82 to 88 %, and four stop at
  12 to 59 % (the limitations say why). The first tracing was given 124 of them. In 79 it clears less, in
  28 the same and in one more (67 for 35 %); sixteen had no result when stopped after 90 or 150 s, where
  this one takes seconds.
- **Depth of cut**, read on a height map of the stock. At a step down of 5 mm one of 427 of those pockets is
  cut deeper anywhere, on 6 mm², and two of 702 shapes, on 1.1 and 0.3 mm². With the first tracing it is 7
  of the 120 pockets that had a result, on 1.7 mm² at most, and 5 of 234 shapes, on 626 mm² at worst
  (Entry at Plunge, at the fine steps). The pocket with posts of the reference projects has 4.1 mm² of it;
  with the first tracing it had 1.6 mm², without the wall pass.
- **The reference projects** (tests/perf): time 523 to 483 s on the pocket with posts (451 to 412 s
  without the wall pass), 607 to 602 s on the filleted pocket and 747 to 738 s on the dome, with 56 to
  61 lifts, 53 to 56, 35 to 21 and 36 to 31. Their two rest roughings take 1 and 1.5 s longer (43 and
  164 s). None leaves more. No gouges and no errors in the simulation.

When the method replaced the traced passes of DL-0018 and DL-0031 (2026-11-29) it was measured on the
maintainer's titanium part (114 × 54 × 36 mm) at their benchmark settings: Ø12.7 flat end mill, 50%
stepover, 110 in/min, 31.75 mm step down, 0.508 mm allowances, a 4° helix.

| | Traced passes | Constant engagement |
|---|---|---|
| Time | 92.7 s | 71.2 s |
| Feed plunges over 2 mm | 11 (229 mm, 19.6 s) | 0 |
| Full retracts / hops | 12 / 2 | 11 / 0 |
| Largest engagement (limit 90°) | 180.5° | 89.5° |
| Feed over the limit + 2° | 56.3 mm | 0 mm |
| Left over what the tool reaches | 3 mm³ | 51 mm³ (hairlines on 3 mm²) |

**Performance.** What keeps the planning short, in the order of what it took off:

1. The remaining material's outline, simplified after each trace (above): the island shape from 264 s
   to 6 s, the titanium part from 13 min to 44 s.
2. A node of the depth field says how far off the stock's edge is, so reading the load skips as much
   of the tool's edge as that says is clear.
3. The helix's place in a closed area found on a rough outline (14 offsets at 0.05 mm instead of
   24 of the exact area): the titanium part from 60 s to 24 s.
4. The fronts kept from one round to the next while nothing is cut.
5. What the levels above cleared, worked out once for each piece of a level and not for each thing that is
   cut from it (Issue 653).

The plate of Issue 653 is planned in 5.1 s with the 6 mm mill, where the first tracing took 10.0 s, and in
4.6 s with the 10 mm one (3.8 s). The reference projects, in turn on one machine, first / now:

| | Planning [s] |
|---|---|
| Pocket with posts | 11.3 / 10.9 |
| the same without the wall pass | 16.7 / 19.4 |
| its rest roughing | 24.2 / 19.0 |
| Filleted pocket | 4.1 / 3.0 |
| Dome | 8.3 / 5.5 |
| its rest roughing | 13.8 / 11.7 |

Six of the settings on the fourteen shapes above: 140.9 to 73.8 s.

## Known limitations

- The patent gate is open (IP-0004).
- **The films along the walls of other levels are not in the load.** A level's last pass leaves a cell
  (0.03 to 0.15 mm) past the allowance on the walls. What it hands on as cleared does not say so, so a
  cut that runs beside a wall another level cut meets that much more than it was told of. In the tests
  a 10 mm mill on the plate of Issue 653 reaches 78.8° where the limit is 78.5°, and at a tenth of the
  diameter 39.2° of 36.9° for half a millimetre in the gap (the first tracing, which was told nothing of
  other levels: 86.0° and 143.9°). Counting the film in the load was tried. It takes a degree or less
  off such spots, and moved passes by up to 0.15 mm in 17 of the 36 variants above, so it is the
  maintainer's to decide.
- **Spots still over the limit:** the joint of two arcs in the 1.3 D gap (1.1° for 0.08 mm); under a
  load limit of a tenth of the diameter, up to 4° for 0.3 mm beside the films and wedges of other
  levels, in 22 of the 984 jobs above; and the dome's rest roughing, which reaches 83° of 78.5° (the
  first tracing 86°), 92 mm of its 2,750 mm being more than 1° over. Rest roughing plans on the
  in-process stock the simulation keeps, the replay on what the roughing before it really left.
- **Necks hardly wider than the mill** keep what cannot be cut within the limit, for a smaller tool.
- **With Entry at Plunge a closed pocket is left whole**, without a plunge or a message (Closed areas,
  above). The first tracing still went on at the fine and the flats' levels, by plunging into the stock
  under them and cutting it at full width. A load limit of the tool's whole diameter would allow the
  full-width cut after a plunge, but the planner keeps 1° under the limit, so the pocket is left there
  too. (The first tracing plunged there and then cut nothing.)
- **A level also cuts what the one above left over its own stock**, deeper than the step down then. At the
  end of a gap that narrows to the tool's width, for one, a level can get a little further in than the one
  above it. The depths of cut above come from this. The first tracing did the same.
- **An open front is tried at one point only**, the first along it that the tool can reach. Where stock a
  level above left stands over that point and there is no way to it at depth, the front is given up, though
  it may be free further along. That stops the four pockets above, and the first tracing in the same way.
- **Smallest piece is also the least a start must take**, so a large one under a light load limit can
  leave a whole plug: 5 mm² with a 6 mm mill at a tenth of its diameter left 604 and 326 mm³ more than
  the first tracing in two gaps, which that had driven through at full width.
- **A polygon offset could come out inside out** when its topmost piece was a hairline (1e-6 mm²) whose
  outline rounding had reversed: Clipper2 takes the direction of the topmost path for all of them.
  Specks are dropped before such offsets here. `geom2d::offset`, which every operation uses, no longer
  does it either (DL-0018, "Slivers whose outline runs backwards").
- **Ledges narrower than two cells** (0.3 mm from a 10 mm tool up) are not worth an entry, so a fine
  step that only has such a ledge to take is skipped: four of the seven on the plate's taper with the
  10 mm mill, as with the first tracing.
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
- A sharp inside corner of the area (the tool touching the part on both sides) is not finished at
  small stepovers: at the corner the tool's arc of contact is the angle between the two walls'
  normals however thin the cut, so under a limit below that the wall pass stops short and a
  crescent stands (0.4 mm at a 37° limit on the titanium part). It is left for the finish. That is a
  limit of the geometry, not of the method: in a corner of radius R a tool of radius r taking a radial
  depth a is engaged over acos(((R − a)² − (R − r)² − r²) / (2 r (R − r))), which for the titanium
  part's 0.26" corners and its 1/2" tool reaches 37° at a = 0.05 mm and 90° at 0.25 mm; with the 0.02"
  allowance the wall there is tighter than the tool, and the tool touches both sides.
- The passes all go one way, so each is followed by a way back across what was cleared (a fifth
  of the time on the titanium part at 50% stepover, more at small ones). Those that cut nothing
  run at the cutting preset's **Link feed** (#331), a feed the user sets (ADR-0004); a way that
  cuts (a feed over a step or two from where the last cut ended, the way over from where a
  lifted tool came down when it cuts) keeps the cutting feed. A file saved before the Link feed
  existed has none: it reads 0, and 3D roughing refuses to generate until the user sets it (the
  maintainer's decision; no value is filled in for them).
- The simulation's timeline (`toolpath::moveDurations`) still takes rapids at the default rate;
  the estimate shown with an operation and the command line's listing take the machine's
  (`document::machineLimitsFor`).
