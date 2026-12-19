# DL-0034: Fixture avoidance and tool holders from solid models

- **Status:** implemented
- **Module:** libs/strategies (`ObstacleField`, `KeepOutMap`, `ReEntry`, `avoidObstacles` in
  `Avoidance.hpp`; `KeepOut` in `Common.hpp`; `zLevelRough`, `pocket`, `flatFinish`),
  libs/cad (`holderOutline` in `Revolve.hpp`), libs/tooling (`Holder`, `makeHolder`),
  libs/document (`Setup::fixtures`, `fixtureClearance`, `Document::addImportedFixture`,
  `removeModel`), GUI (setup page, holder tab of the tool library)
- **Patent gate:** low (citation only). Trimming a toolpath against check surfaces with a
  drop-cutter and lifting over them, and approximating a holder by its revolved envelope, are
  long-established CAM practice; nothing here controls engagement or optimizes links.
- **Author(s):** OxCAM contributors

## Problem

Parts sit in vises, on plates and under clamps. A toolpath that ignores them crashes the tool
or the holder into the fixture. Fixtures are STEP models like the part, held per setup (a
second setup holds the flipped part its own way). Every 3-axis milling toolpath must keep the
tool, its shank and its holder a clearance away from them, without each strategy knowing about
fixtures.

Holders existed as revolved outlines but could not be made or edited. Vendors publish holders
as STEP solids; the outline must be derived from them so it is never smaller than the solid.

## Approach

### Fixtures in the project

`Setup::fixtures` lists models of `Project::models` (placed like the part, in the project
frame: a fixture modelled around the part in CAD lands in place). `fixtureClearance` (1 mm by
default) is the closest approach. Importing a fixture adds the model and lists it in one undo
step; removing a model removes every reference to it. Fixtures show in the view with their own
setup only, in a darker steel blue.

### The safe height field

`ObstacleField` gives, for an XY tool position, the lowest tip height that keeps the clearance.
The tool assembly is a stack of solids of revolution that each reach upward without end:

1. the cutting part: for flat, ball and bull-nose end mills the exact torus grown by the
   clearance (`Cutter::offset`, its tip the clearance lower); for other shapes a cylinder of the
   largest cutting radius grown by the clearance, its bottom the clearance below the tip;
2. a cylinder wherever the tool body (above the cutting length, up to the holder face at the
   stickout) or the holder grows wider than everything below it. The outlines are discretized;
   each segment is a band at the larger radius of its ends. Bands that start within
   max(2 mm, height / 16) above the last cylinder widen it instead of adding one (conservative,
   and few drop-cutters).

Each solid's drop-cutter height on the obstacle mesh, less the height of its bottom above the
tip, is the height that solid needs; the safe height is the largest. Above the mesh top plus
the clearance nothing is in reach, and nothing beyond the largest radius in XY.

### Trimming a toolpath

`avoidObstacles` walks the moves, tracking where the original path is and where the tool is:

- **Feed moves** (lines; arcs that need trimming become lines within the chord tolerance) are
  sampled at most half the cutter's reach apart: the safe height's plateaus are at least twice
  that wide, so no obstacle fits between two samples. Where a sample is below the safe height
  the move is cut at the boundary (bisection to 0.1 µm on the free side) and the tool lifts.
- **Resuming** at the next free point: rapid straight up (free above a free point), across at
  max(retract, the highest safe height along the XY line), down to the retract height and a
  plunge at the plunge feed to the cut.
- **Rapids** that pass too close are routed up, across and down; a rapid into a blocked point
  leaves the tool where it is until the path comes free.
- **Drilling cycles** whose hole bottom is below the safe height are left out; the travel to the
  next hole goes over the obstacle.
- With cutter compensation the path is the contour, so the clearance grows by the tool radius.

Warnings report the stretches of cutting left out (and their length), raised rapids and skipped
holes. Generation runs the pass last (after smoothing) on every 3-axis milling operation of a
setup with fixtures. Multi-axis and wrapped (4th-axis) toolpaths are not trimmed: the tool and
holder are checked along them against the fixtures and workholding (DL-0100). Where one comes
within the clearance it is still generated, with those places kept and shown, and one that touches
them is not posted (DL-0106). Turning keeps clear of what turns with the spindle its own way
(DL-0035). The toolpath key includes the holder when the setup has fixtures, and the clearance
through the setup.

### Holders

`Holder` gains a vendor and part number, `length()` and `maxRadius()`; `makeHolder` builds a
stepped outline (a nose that may taper, a body, the flange up to the gauge line). The tool
library dialog has a holders tab: new, from dimensions, point-by-point editing, duplicate,
delete (tools using it lose it), and STEP import.

`holderOutline` turns a solid into an outline:

1. Tessellate with half the tolerance. The axis is the model axis across which the bounding box
   is roundest (the longest such axis on ties), through the box centre; or the one chosen.
2. Cut the length into up to 1200 slabs (at least 0.1 mm). Clip every facet to each slab it
   spans; the largest distance from the axis in a slab is at a corner of the clipped facet
   (distance from a line is convex).
3. The flange is the widest slabs. The tool comes out of the end farther from it, and the top of
   the flange (towards the spindle) is the suggested gauge line; the outline stops there unless
   another length is given (the taper inside the spindle is not part of a holder).
4. Each slab boundary takes the larger radius of its two slabs, so straight lines between
   boundaries contain every slab; a Douglas-Peucker pass on r(h) with the tolerance as radial
   error thins the points, and the tolerance is added back to every radius.

The import dialog shows the outline and lets the axis, the tool end and the gauge length be
changed; a warning appears when the model is not round about the axis.

## Sources

- C. Ericson, *Real-Time Collision Detection*, Morgan Kaufmann, 2005 (polygon clipping against
  planes, 8.3).
- D. Douglas, T. Peucker, "Algorithms for the reduction of the number of points required to
  represent a digitized line or its caricature", *Cartographica* 10(2), 1973.
- The drop-cutter of DL-0016.

## Deviations from sources

Douglas-Peucker measures the radial error of r(h) rather than the perpendicular distance, so the
result can be pushed out by exactly the tolerance and stay outside the solid.

## Correctness and tests

- **Safe heights** (`tests/unit/strategies/AvoidanceTest.cpp`): over a clamp, beside it in the
  rounded clearance, out of reach; with a holder, the nose and the flange set the height beside
  a clamp at their heights above the tip.
- **Facing round a clamp:** no tool position (rapids included, densely resampled) within the
  clearance, the face beyond the clamp's reach still cut, warnings.
- **Holder against a tall wall:** passes the cutter could make are left out where the holder's
  nose would come within its clearance; without the holder they stay.
- **Drilling:** the hole under a clamp is left out, the travel goes over it.
- **Unchanged** toolpaths far from the obstacles.
- **Document** (`GenerateTest.cpp`): a stepped pin standing through the block keeps facing
  clear; the clearance and the holder change the toolpath key; removing the model removes the
  fixture. Project round-trip and validation of fixtures (`ProjectTest.cpp`).
- **Holder outline** (`tests/unit/cad/RevolveTest.cpp`): the stepped shaft's outline is never
  inside it and within two tolerances of it; automatic axis and tool end; the gauge line at the
  top of the wide part; explicit lengths; asymmetry about the wrong axis.
- **CLI:** `fixture_project.ocam` (the block in vise jaws, the tool in a collet chuck) generates
  with the profile trimmed at the jaws.

## Known limitations

- **3-axis only.** Multi-axis, 4th-axis and turning toolpaths are not trimmed. Multi-axis and
  wrapped toolpaths that reach the fixtures or workholding keep the places and show them, and are
  not posted where they touch (DL-0100, DL-0106); turning keeps clear its own way (DL-0035).
- **Conservative shapes.** Every solid reaches up without end, so a narrow neck above a wide
  head (slot cutters, lollipops) and room under an overhanging clamp are not used. Non-torus
  cutters are cylinders.
- **No re-routing of cuts** in the strategies that do not cut level by level: what they would
  cut too near an obstacle is left uncut (the warnings say so). 3D roughing, pockets and flat area
  finishing plan around the obstacles (amendment below).
- **The holder against the part** was not avoided, only reported by the simulation. Since
  DL-0114 (#159) the shank, where wider than the cutting part, and the holder keep the
  operation's holder clearance from the part, with the same field without its cutting part
  (`ToolReach::AboveCutter`).
- **Re-entries** (amendment below) know the operation's feed height, not the material under it:
  a ramp starts at the feed height over the operation's top even where earlier levels or
  operations cleared the material above the cut, and may be long. A helix is not tried.
- **Fixtures are not in the simulation's collision checks** yet.

## Amendment: the operation's Collision detection (DL-0114, #159)

Fixture avoidance is what an operation's **Collision detection** does under its default, Avoid /
trim; projects saved before read as that. **Fail** refuses a 3-axis toolpath at any place within
the clearance instead of trimming it (`sim::checkFixtures` names the body, the tool part, the
place and the move), and **Disabled** checks and changes nothing. The trim's warnings are unchanged; `AvoidanceParams::warnings` off lets a caller word
its own (the part's, DL-0114).

## Amendment: planned around in the strategies, entered again by the entry (#174)

The trim resumed a cut by rapiding to the retract height, across, and feeding straight down at
the plunge feed to the middle of the pass: on a 3D roughing in a vise, 30 to 80 mm through the
stock at every level, with no lead or entry. A toolpath enters material only by the entry and
leads the user chose (#169); where that cannot get back in, the stretch is not cut.

**Level by level, in the strategy.** Under Avoid / trim, generation gives 3D roughing, 2D pockets
and flat area finishing the places the tool may not go at each height (`KeepOut`, one per obstacle
field: the fixtures and workholding, and the part for the shank and holder, DL-0114). The strategy
library sees only a function from a tip height to tool-centre regions: no document types. `KeepOutMap` makes it from an `ObstacleField`: the safe height sampled once on a grid (at
most half the narrowest solid's reach apart, as the trim samples a path) over the obstacles' reach
within the stock and twice the tool's diameter around it (at most 0.5 mm apart); the regions
above a height are its iso-regions (`geom2d::isoRegions`, interpolated), grown by a margin: a
cell's diagonal (what the interpolation may misplace an edge by), 0.05 mm, the chord tolerance
and the smoothing tolerance when smoothing is on, so a pass that follows a region's edge, smoothed
after, stays clear. Locating the edges on the field itself (bisection with the exact predicate)
took over two minutes a level on the bracket of #174, where the holder's solids drop on a fine
part mesh: the margin, at most 0.76 mm more material left by an obstacle, is the price. The safe
height only grows downward, so a place free at a level is free above it: the entries from above
(helix, ramp, plunge from just over the level above) and the approach to them, being over free
places, stay clear. In rest roughing, an entry in the air beside the part zone comes down from
the retract height at the plunge feed (the in-process stock over the part is nobody's material,
of any height); a keep-out widens the part zone, so more entries beside it do so. On the bracket
of #174 (feed height at the retract height) these are the only long feed moves down.

Each level then treats the regions as part:

- **3D roughing** unites them with the level's forbidden tool centres (as the machining boundary,
  DL-0103): the part zone, what the level's material is cut down to, shrinks back by the radius,
  so the material only those places reach is left standing; the clearing's passes, entries,
  leads and links at depth stay out of them, and the deeper levels' columns take what a
  shallower level can reach and the deeper cannot.
- **Pockets** clear each level within the pocket's area less the regions (its own loops, the
  cutter's link area and the residual clean-up), skipping a level they cover.
- **Flat area finishing** unites them with each flat's forbidden centres: no pass, side entry or
  link goes there.

The material left standing for an obstacle is not warned about (amendment below). The trim
still runs after (a safety net) and finds nothing to trim on them: the tests check this.

**Re-entering a trimmed cut.** The other strategies' toolpaths are still trimmed. Where a feed
move comes free again, `avoidObstacles` now goes over the obstacle to above that point and
(`ReEntry`, from the operation):

- a cut at or above the feed height: a rapid down to it;
- **Plunge** entry, or a cut at or above the material's top (the operation's top, where its
  entries come down into the material): a rapid down to the **feed height**, then the plunge feed
  to the cut;
- **Ramp** (the entry of operations that have one, else a ramp at the cutting preset's ramp
  angle): a rapid to the feed height over a point ahead on the pass, then down along the rest of
  the pass at the ramp angle and the ramp feed, back and forth over it where it is shorter than
  the ramp (as `PathBuilder::rampAlong` laps a loop). The pass ahead is followed through the
  following feed moves up to a rapid or a plunge, as far as it stays clear; it must be at least
  the tool's radius long (as a pocket's ramp needs of its loop). The ramp never goes below the
  pass, so it is as clear of the part and the obstacles as the pass;
- **Helix**: not tried. Only the level-based strategies have it, and they plan around the
  obstacles.

Where the entry does not fit, the tool stays up and the cut is left out up to the next rapid, or
the next place it comes free after an obstacle again; nothing plunges and nothing is said. Every
feed is the one set: the ramp feed for ramps, the plunge feed only for
plunges (ADR-0004). `kToolpathRevision` 46.

Tests (`AvoidanceTest.cpp`, `WorkholdingTest.cpp`): the keep-out map of a clamp at heights; 3D
roughing around a vise jaw with a helix and a plunge entry (no tool position within the clearance,
no plunge from the retract height or straight on to a cut, the passes along the jaw past its
reach, the levels above it to the stock's edge, nothing left for the trim, plunges from just above
the level); 3D roughing keeping the holder out of a deep slot; a pocket cleared around a clamp;
parallel finishing trimmed by a clamp re-entered by a ramp from the feed height at the ramp feed,
by a plunge from the feed height, left uncut where the ramp does not fit, and with a helix entry;
and in the document, 3D roughing of the block in the test vise (Disabled runs into the jaws, Fail
refuses, Avoid / trim plans around them without a warning).

## Amendment: no warning for trimming (#176)

The maintainer, reviewing #176: trimming a toolpath to avoid the fixtures is the expected
behaviour, and why Avoid / trim is on, so it is not worth a warning. Under Avoid / trim nothing
says that a toolpath was trimmed, planned around an obstacle, had its rapids raised or had holes
skipped: `avoidObstacles` adds no warnings (`AvoidanceParams::name`, `clearance` and `warnings`
are gone), the keep-outs carry none, and generation adds none for the part. The counts stay in
`AvoidanceResult`; the toolpath shows where it was trimmed. Fail still refuses the toolpath,
naming the place, and Disabled still checks nothing. This replaces the warnings of the first
design above and of the #168 and #174 amendments.

The operation's Shank / neck (#175, on by default) keeps the neck and a shank no wider than the
cutting part `kShankTouch` (0.05 mm) off the part. The part's keep-out leaves them out (the holder
and a wider shank only): they could rub only beside the cutter's own reach, nearer the walls than
the keep-out map's margin, which would keep the passes off a wall a neck clears. The trim keeps
them off exactly, as #175 does. The #174 change is `kToolpathRevision` 46 (#175 took 45).

## Amendment: keep-out edges located on the field (#317)

A 3D flat finish under Avoid / trim went round a bolt head of the workholding in a staircase. The
grid stored "nothing in reach" as a value a million millimetres down, so the interpolated
crossing between a sample in reach and one out of it always fell on the first: every keep-out
edge ran along grid points, and the passes followed the steps (0.1 to 0.5 mm).

The grid still finds the edges; each edge point is then located on the field. `at(z)` gives
`geom2d::isoRegions` the exact predicate (the safe height at a point is above `z`) with
`cover` set: every crossing on a grid edge is bisected to the tolerance and kept on the outside,
and where the region bulges past the chord between two edge points by more than the tolerance
(a curved or cornered edge inside a cell), the boundary point found across its midpoint is added,
recursively. A chord that cuts into the outside is left as it is (the keep-out only holds a little
more there): the refinement there, which the free regions of multi-axis wrapping need, is what
recursed every chord on a concave edge down to a few tolerances long and took the minutes a level
the first design measured. One test per chord where nothing bulges. The tolerance is a
thirty-second of the grid spacing, between 0.002 and 0.01 mm; the regions grow by twice it, with
the margin asked, in place of a cell's diagonal (up to 0.71 mm).

The keep-outs come out faster than before on every heavy case measured (the narrower margin
leaves less to plan around): the document's 3D roughing in a vise 71 s to 65 s, the strategy's
vise jaw 31 s to 15 s, the holder kept out of a deep narrow pocket 2.3 s to 1.9 s, the shank on a
4th axis 7.2 s to 5.1 s (Debian test VM, whole test cases). Test (`AvoidanceTest.cpp`): a bolt
head beside a flat, its keep-out's edge within 0.04 mm of a circle, and the flat finishing pass
beside it within 0.05 mm of one, clear of the bolt and with nothing for the trim.
`kToolpathRevision` 51.

## Amendment: corners off a chord's midpoint (#340)

The `cover` refinement above tested each chord at its midpoint only. That is enough where the
edge between the two edge points is convex: the bulge past the chord is then at least half its
depth at the midpoint, and the recursion takes it down to twice the tolerance. It is not enough
where the edge crosses the chord, as at a step in a fixture's outline (two blocks side by side, a
clamp against a jaw): a square corner near one end of the chord can stand past it by up to half a
cell's diagonal while the midpoint is clear, and the keep-out lost its cell-diagonal allowance in
#317.

Each chord is now tested the tolerance outside it at its midpoint first (a round edge comes out as
before), then at points along it at most twice the tolerance apart, nearest the middle first; the
first one inside the set is where the boundary point is searched for and the chord split. A corner
of angle `a` that sticks out by `d` is `2 (d - tolerance) tan(a / 2)` wide at the probes, so one
that slips between two sticks out by at most `tolerance (1 + 1 / tan(a / 2))`: twice the tolerance
at 90 degrees or more, 2.73 times at 60, 4.73 times at 30. A part of the set narrower than twice
the tolerance where it crosses the chord can slip through farther; the obstacles here are widened
by the tool's reach, so that is not a fixture's corner.

The keep-out grows by `tolerance (1 + 1 / tan(15 degrees))`, 4.73 times the tolerance (0.047 mm at
the 0.5 mm grid), so obstacles' corners down to 30 degrees stay inside it. Sharp corners arise
only with ball and bull nose cutters at levels just under a fixture's top, where the cutter's
reach of the fixture shrinks to nothing; a flat end mill rounds every corner by its radius.

Considered, with the bound for corners sharper than 90 degrees put to the maintainer:
- the allowance of twice the tolerance alone, corners under 90 degrees up to 2.73 times the
  tolerance (0.027 mm) out at 30 degrees;
- probes closer together, `2 tolerance tan(a / 2)` apart, to hold twice the tolerance down to
  `a`: 3.7 times as many at 30 degrees;
- a wider allowance (chosen): no cost in time, 0.027 mm more clearance from the fixtures than
  twice the tolerance;
- an allowance of half a cell's diagonal on chords the probes cannot clear: the probes cannot
  tell such a chord from any other, so it would be every chord, the margin #317 removed.

Probes along the chord cost about its length over twice the tolerance where nothing bulges (up to
35 on a cell's diagonal at the 0.5 mm grid, where the tolerance is 0.01 mm), only at the edges.
The heavy cases take as long as before (Debian test VM, whole test cases): the document's 3D
roughing in a vise 62.3 s both, the strategy's vise jaw 14.1 s to 13.8 s. Tests: geom2d
`ContourTest.cpp` (corners of 90, 60 and 30 degrees anywhere in a cell, off the chord's midpoint,
within `tolerance (1 + 1 / tan(a / 2))`) and `AvoidanceTest.cpp` (a step in two blocks' outline,
and a 30-degree spike on a block, moved across a cell at the 0.1, 0.25 and 0.5 mm grids, every
place the tool would touch kept out).
`kToolpathRevision` 53.
