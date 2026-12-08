# DL-0114: Collision detection on operations, and the holder against the part

- **Status:** implemented
- **Module:** libs/strategies (`kCollisionKey`, `kHolderClearanceKey`, `collisionMode`,
  `ObstacleField` with `ToolReach::AboveCutter`, `AvoidanceResult::topLeftOut` and `parts`),
  libs/sim (`FixtureCheckOptions::cutter`), libs/toolpath (`FixtureHit::part`), libs/document
  (`checkCollisions` in `Generate.cpp`, `collisionDetection`, `FixtureHits.hpp`, `lowerSetup`),
  libs/agent (the generate report), apps/opencam-gui (`PropertyPanel` issues box,
  `MainWindow::operationInfo`)
- **Patent gate:** low (citation only). Checking the shank and holder against the part model
  with a clearance, and leaving out what they cannot reach, is long-established CAM practice;
  the checks are those of DL-0034, DL-0035 and DL-0106 with the cutting part left out.
- **Author(s):** OxCAM contributors

## Problem

Issue #159. How an operation dealt with collisions was fixed: 3-axis toolpaths were always kept
clear of the fixtures and workholding by trimming (DL-0034, DL-0035), multi-axis and wrapped ones
kept the places and were not posted on a contact (DL-0106). The user could not ask for generation
to fail instead, or turn the checks off. And the holder and shank were never checked against the
part: a deep pocket cut with a short tool drove the holder into the part with no warning, found
only by the simulation if it was run.

## Approach

### The setting

Every milling operation (all but turning, the bar pull and the spindle transfer; probing has its
own rules, DL-0090) has two common parameters on its Heights tab (`collisionParams` in
`Common.cpp`):

- **Collision detection** (`collision_detection`): Disabled / Avoid / trim / Fail, default
  Avoid / trim. The default lives only in the `ParamDef`; `strategies::collisionMode` reads it
  through `ParamReader`, so a project saved before reads as Avoid / trim and nothing changes for
  it. Its tooltip says what each choice does, and that the stock is not checked against the holder.
- **Holder clearance** (`holder_clearance`, 1 mm, shown unless Disabled): the closest the shank
  and holder may come to the part.

**Why a holder clearance of its own**, not the setup's fixture clearance: the fixture clearance
is the setup's margin to the workholding, set once on the setup page, labelled and explained
there as such. The margin to the part is a property of the cut (how deep, which tool), and a user
reading "the setup's fixture clearance is 1 mm" in a message about the holder on the part would
look in the wrong place. One more value on the operation is the clearer of the two.

| Choice | 3-axis | Multi-axis and wrapped |
|---|---|---|
| Disabled | No avoidance, no check: the strategy's own toolpath | No check, no places |
| Avoid / trim | Fixtures trimmed as DL-0034; the part as below | Places kept (DL-0106), the part's too |
| Fail | Any place within a clearance refuses the toolpath | The same |

Turning keeps clear of the chuck as it always has (it has no setting). Holes on a lathe's
spindle axis (DL-0043) are refused near the chuck as before under Avoid / trim and Fail, and not
checked under Disabled.

### What is checked against the part

Only what is above the cutting part: the shank where it is wider than the cutting part, and the
holder. The cutting part is meant to touch the part. A shank no wider than it follows where it
cut: on a wall deeper than the flutes it is at the wall's distance, which is the stock to leave,
not a collision, and checking it with a clearance would trim every deep wall cut with a straight
shank. A neck narrower than the cutter is not checked either.

- **3-axis:** `ObstacleField(part, tool, holder, clearance, ToolReach::AboveCutter)` leaves out
  the cutting part's solid; the stack starts with the first band of the shank (from the flutes'
  top) or holder wider than the cutting part. Its ceiling is the part's top less the lowest
  solid's bottom, so tip positions higher than that (most of most toolpaths) are not sampled.
  Each solid has a name (`pieceName`), and `safeHeight(xy, &piece)` says which sets the height,
  so the warning names the shank or the holder.
- **Multi-axis, wrapped and Fail:** `sim::checkFixtures` with `FixtureCheckOptions::cutter`
  off, against one body: the part model, by its name.

### Avoid / trim

**3-axis:** `avoidObstacles` runs twice: on the fixtures and workholding as before (the whole
tool at the setup's fixture clearance), then on the part (above the cutter, at the holder
clearance). Feed moves where the shank or holder would come too close are left out; the tool
lifts to the retract height (or what the part needs) and comes down at the plunge feed where the
cut can go on, as fixture avoidance does. Holes whose bottom is deeper than the holder lets the
tool go are skipped. The warning is worded by the document layer
(`AvoidanceParams::warnings` off), from the result:

> T1: the holder would reach the part below Z -9.000 mm, 222.756 mm of the toolpath left out. Use
> a longer tool or holder

`AvoidanceResult::topLeftOut` is the highest tip height of what was left out (the "below Z");
`parts` the solids found in the way there. A tool long enough changes nothing: no sample is in
the way, and every move is pushed as it was.

**Multi-axis and wrapped:** they cannot go around, so the places are kept as `FixtureHit`s with
`part` set, `body` the part model's name and `clearance` the holder clearance (DL-0106). The tree,
the page, the view, the simulation's links and posting's refusal of a contact treat them as the
fixtures' hits. The messages say them apart: "the part '<name>'", "the operation's holder
clearance", and the fixes "use a longer stick-out or a slimmer holder", "use a tool with longer
flutes or a slimmer shank", "keep the operation out of what is deeper than the tool reaches" and
"lower the operation's holder clearance" (only when nothing touches).

### Fail

Generation is refused at the first check that finds a place: the toolpath (its cycles expanded)
is checked with `sim::checkFixtures`, the whole tool against the fixtures and the shank and holder
against the part, 3-axis and multi-axis alike. The message is the hits' sentences
(`collisionFailure`), in the setup's WCS and the display unit, each place with its move as the
simulation counts them:

> Collision detection is Fail, and the toolpath reaches the part: The holder touches or cuts into
> the part 'block_pocket' at X 47.000 Y 31.000 Z -9.056 mm, move 68. To fix it: use a longer
> stick-out or a slimmer holder; or keep the operation out of what is deeper than the tool
> reaches. Or set Collision detection to Avoid / trim.

Under Fail the exact convex check decides, while Avoid / trim uses the field, whose solids reach
up without end: a place the field trims may pass under Fail (an overhang it treats as solid).
With cutter compensation the path is the contour: both checks add the cutter's radius to the
clearance and take it off the distances.

### Disabled

Nothing is checked, nothing is changed: the toolpath is the strategy's own, with no places. It is
never silent: the operation's page shows an info line in a blue box ("Collisions are not checked
(Collision detection is Disabled): ..."), the tree's tooltip says it, the generate report adds a
`collision_note`, and posting adds the same as a warning, prefixed by the operation's name. The
program is posted: nothing is known that would refuse it. The simulation still finds collisions.

### The cache, the report

`FixtureHit::part` is saved in the toolpath JSON (`"part": true`, written only when set). The
toolpath key now includes the operation's tool holder whenever it has one (it mattered only with
rest machining or fixtures before). `kToolpathRevision` 42: the default now trims places it used
to cut. The generate report (CLI and MCP) gives each operation's `collision_detection`, each hit's
`part`, `part_contact` (a contact on the part) next to `fixture_contact` (any contact: what
posting refuses), and the note under Disabled.

## Alternatives considered

- **The setup's fixture clearance for the part too.** See above: the margin to the part belongs to
  the cut, and the messages would point at the setup page.
- **Check the whole shank.** Flags every wall deeper than the flutes cut with a straight-shank
  tool, at the stock to leave from the wall: noise that hides the real collisions (a wider shank,
  a holder).
- **Check the stock.** Rest stock depends on the operations before and is left to the simulation;
  a possible follow-up.

## Tests

- `test_strategies` "obstacle field: only the shank and holder, against the part": the cutter left
  out, the pieces' names, the shank's height beside a wall, the ceiling; a straight shank leaves
  only the holder, and no holder nothing. "avoidance: the holder keeps out of a deep pocket in the
  part": the levels below the holder's reach left out, `topLeftOut` and `parts`, no warnings of
  its own; a tool long enough changes nothing.
- `test_sim` "the shank and holder against the part, without the cutting part": a wider shank
  reaches into a wall cut deeper than the flutes, not shallower; a straight shank is not checked.
- `test_document` "collision detection: the holder kept out of a deep narrow pocket" (block
  pocket, a 6 mm tool 8 mm out of a Ø30 chuck): a project without the value reads Avoid / trim;
  the levels below the holder's reach are left out with the warning; a larger holder clearance
  reaches less deep; Fail refuses naming the holder, the part, the place and the move; Disabled
  cuts to the floor and posts with the warning; a tool long enough changes nothing under Avoid /
  trim or Fail and posts without a word about collisions. "the shank on a 4th axis is flagged
  against the part" (the rotary project, a 12 mm shank 2 mm above the tip): the same moves with
  the places kept on the part, their messages and JSON, posting refused ("it runs into the
  part"), Fail refused, Disabled with no places and posted with the warning.
- `test_document` "the vise template holds the stock and keeps toolpaths clear" (3-axis): Fail
  refuses naming a jaw, the place and the move; Disabled gives the toolpath without the vise;
  back to the default, trimmed again. "a chuck on a 4th axis turns with A, and wrapped toolpaths
  keep clear of it": Fail refuses the pocket into the jaws; Disabled has the same moves and no
  places, and posts with the warning.
- `test_agent` "the toolpath report gives the places a wrapped toolpath runs into the
  workholding": `collision_detection`, `part`, `part_contact`, and the note under Disabled.

## Known limitations

- **The stock** is not checked against the shank and holder: the simulation checks it.
- **Conservative solids** (DL-0034): under Avoid / trim each solid reaches up without end, so an
  overhang of the part is treated as solid above.
- **Plunges** back into the cut after a lift are straight down at the plunge feed, into whatever
  stock the strategy had not reached yet; as for the fixtures.
- **Lathes:** turning, and holes on a lathe's axis, keep clear of the chuck their own way; the
  part is not checked against a turning tool.
