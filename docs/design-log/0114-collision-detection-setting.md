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
  Labelled "Collisions" on the page.
- **Holder clearance** (`holder_clearance`, 1 mm, shown unless Disabled): the closest the shank
  and holder may come to the part. Labelled "Holder gap" on the page.

The labels are short because the Heights tab must fit the Properties dock at its narrowest
(`gui.page_width_*`): "Collision detection" widened the label column past it. "Holder gap" also
keeps it apart from the Clearance height on the same tab.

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
  Each solid has a name (`pieceName`), and `safeHeight(xy, &piece)` says which sets the height.
- **Multi-axis, wrapped and Fail:** `sim::checkFixtures` with `FixtureCheckOptions::cutter`
  off, against one body: the part model, by its name.

### Avoid / trim

**3-axis:** `avoidObstacles` runs twice: on the fixtures and workholding as before (the whole
tool at the setup's fixture clearance), then on the part (above the cutter, at the holder
clearance). Feed moves where the shank or holder would come too close are left out; the tool
lifts to the retract height (or what the part needs) and enters again where the cut can go on, as
fixture avoidance does: from the feed height by the operation's entry, or not at all (DL-0034,
amended for #174). 3D roughing, pockets and flat area finishing plan their levels around the part's
reach of the shank and holder instead, and leave nothing to trim. Holes whose bottom is deeper than the holder lets the
tool go are skipped. Nothing is said: trimming is what Avoid / trim is for (#176; first one short
warning, "Toolpath trimmed to avoid the part", whether moves were left out or holes skipped).
Raised rapids cut nothing differently and say nothing. The toolpath shows where it was trimmed.
`AvoidanceResult::topLeftOut` (the highest tip height of what was left out) and `parts`
(the solids found in the way there) stay in the result for callers that want them. A tool long enough changes nothing: no sample is in
the way, and every move is pushed as it was.

**Multi-axis and wrapped:** they cannot go around, so the places are kept as `FixtureHit`s with
`part` set, `body` the part model's name and `clearance` the holder clearance (DL-0106). The tree,
the page, the view, the simulation's links and posting's refusal of a contact treat them as the
fixtures' hits. Their message is one short line per group: "The tool's shank hits the part",
"The holder is too close to the part"; the places are listed under it, as for the fixtures.

### Fail

Generation is refused at the first check that finds a place: the toolpath (its cycles expanded)
is checked with `sim::checkFixtures`, the whole tool against the fixtures and the shank and holder
against the part, 3-axis and multi-axis alike. The message is one short line
(`collisionFailure`): the tool part, what it reaches and the move of the first contact along
the toolpath (else of the first place too close), counted as the simulation counts them:

> Holder collides with the part at move 68

("is too close to" where nothing touches; "the workholding" for the fixtures.)

Under Fail the exact convex check decides, while Avoid / trim uses the field, whose solids reach
up without end: a place the field trims may pass under Fail (an overhang it treats as solid).
With cutter compensation the path is the contour: both checks add the cutter's radius to the
clearance and take it off the distances.

### Disabled

Nothing is checked, nothing is changed: the toolpath is the strategy's own, with no places. No
message says so: the setting is on the operation's page, where the user chose it, and the generate
report gives each operation's `collision_detection`. A first version showed an info line on the
page and warned when posting; the user found it noise and asked for it to go (2026-12-08). The
program is posted: nothing is known that would refuse it. The simulation still finds collisions.

### The cache, the report

`FixtureHit::part` is saved in the toolpath JSON (`"part": true`, written only when set). The
toolpath key now includes the operation's tool holder whenever it has one (it mattered only with
rest machining or fixtures before). `kToolpathRevision` 43: the default now trims places it used
to cut. The generate report (CLI and MCP) gives each operation's `collision_detection`, each hit's
`part`, `part_contact` (a contact on the part) next to `fixture_contact` (any contact: what
posting refuses).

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
  the levels below the holder's reach are left out without a warning; a larger holder
  clearance reaches less deep; Fail refuses in one line naming the holder, the part and the move;
  Disabled cuts to the floor and posts without a word about collisions; a tool long enough changes nothing under Avoid /
  trim or Fail and posts without a word about collisions. "the shank on a 4th axis is flagged
  against the part" (the rotary project, a 12 mm shank 2 mm above the tip): the same moves with
  the places kept on the part, their messages and JSON, posting refused ("it runs into the
  part"), Fail refused, Disabled with no places and posted without a word about collisions.
- `test_document` "the vise template holds the stock and keeps toolpaths clear" (3-axis): Fail
  refuses naming the workholding and the move; Disabled gives the toolpath without the vise;
  back to the default, trimmed again. "a chuck on a 4th axis turns with A, and wrapped toolpaths
  keep clear of it": Fail refuses the pocket into the jaws; Disabled has the same moves and no
  places, and posts without a word about collisions.
- `test_agent` "the toolpath report gives the places a wrapped toolpath runs into the
  workholding": `collision_detection`, `part`, and `part_contact`.

## Known limitations

- **The stock** is not checked against the shank and holder: the simulation checks it.
- **Conservative solids** (DL-0034): under Avoid / trim each solid reaches up without end, so an
  overhang of the part is treated as solid above.
- **Re-entries** after a lift come down from the operation's feed height by its entry (DL-0034's
  amendment, #174), not from just above the material left there.
- **Lathes:** turning, and holes on a lathe's axis, keep clear of the chuck their own way; the
  part is not checked against a turning tool.

## Amendment: Shank / neck (2026-12-08)

The first version left out a neck, and a shank no wider than the cutting part, on the grounds that
such a shank follows where the flutes cut. The maintainer's rule is the other way: nothing but the
flutes may touch the part. A straight 6 mm shank on a 6 mm cutter with 15 mm flutes, contouring a
30 mm wall in one pass, rubs the wall above the flutes, and the toolpath must not do that.

- **Shank / neck** (`check_shank`, a checkbox under Collisions, on by default, shown with Avoid /
  trim and Fail): the neck, and the shank where it is no wider than the cutting part, are checked
  against the part too.
- **How close counts:** `strategies::kShankTouch`, 0.05 mm, not the holder gap. Rubbing is what is
  wrong: a neck relieved 0.2 mm below the cutter's diameter is there to pass a wall the flutes
  cut, and a 1 mm gap would trim every such tool. Not 0 either: the part is a tessellation, and a
  shank as wide as the cutter beside a wall the cutter finished is exactly at it. A wider shank and
  the holder keep the holder gap, as before.
- **3-axis:** `ObstacleField` with `ToolReach::AboveFlutes` stacks every band of the tool body from
  the flutes' top, the narrow ones grown by `touch` (kShankTouch, plus the cutter's radius under
  cutter compensation). A neck's band is never widened into the band above it (which the field
  does for wider bands within a short window): that would undo the relief.
- **Multi-axis, wrapped and Fail:** `sim::FixtureCheckOptions::narrowShank`, each solid with its
  own clearance (`FixtureCollision::clearance` says which), so a hit keeps the clearance it broke.
- **Off:** as before this amendment.

`kToolpathRevision` 45: the default now trims passes where the shank or neck would rub the part.
Tests whose tools had flutes shorter than the depth they cut (checks of contour and rest-machining
geometry) now use flutes long enough; one chamfer of a plate's bottom outline, impossible from
above, turns Shank / neck off.

## Amendment: nothing left, holes out of reach (2026-12-19)

Issues #402 and #403, found in 0.5.0 testing. Trimming says nothing (#176), but two results of it
told the user something false:

- **A hole deeper than the tool reaches** (the shank or holder would touch the part) had its
  cycle left out. A canned cycle cannot be cut partway, so the hole was not made at all, and a
  drill or tap operation on such holes came out as rapids with an "ok". The maintainer's rule
  (#402): a cycle is never cut to nothing silently. Under Avoid / trim a drilling cycle left out
  on the part now refuses the operation, naming the first hole in the setup's WCS: "The hole at
  X72.000 Y22.000 is deeper than the tool reaches: the shank would touch the part" (with the
  count, "4 holes, the first at ... are", when there are more). This replaces "Holes whose bottom
  is deeper than the holder lets the tool go are skipped" above. A hole under a clamp or vise jaw
  (the fixtures, DL-0034) is still left out: the user put the fixture there.
- **Nothing left to cut.** An operation that cut before the trim (a feed move at the cutting feed,
  or a cycle: `strategies::cutsMaterial`) and cuts nothing after it is refused: "Avoid / trim left
  nothing to cut: the shank would touch the part" ("the workholding" for the fixtures). Entries,
  leads and links alone are not a cut. The trim of each field is checked on its own, so the
  message names the field that emptied it.
- **No re-entry on a lead-out.** A trimmed cut was entered again wherever the path came free. A
  contour beside a wall deeper than the tool reaches came free only on its lead-out, a few
  millimetres off the wall, and was ramped back into it from the feed height at the ramp angle,
  back and forth over those millimetres down to the full depth: thousands of moves piled at one
  spot (6183 on the test bracket). A lead-out whose cut was left out is now left out too
  (`avoidObstacles`). A contour cut in levels keeps the levels the tool reaches, all the way
  round, and leaves the rest without a word, as any trim does.

The messages come from `strategies::trimRefusal`; `checkCollisions` throws them as Fail's are
thrown. `AvoidanceResult::skippedHolesAt` and `skippedHolePieces` say where each hole left out is
and which solid of the tool keeps it out.

**Not done:** a contour cut in one level is not lowered to the depth the tool reaches; it is
refused when nothing is left. Leaving the levels below the reach without a warning stays as
decided in #176; #403 asked for a warning there, which would undo that decision, and is left to
the maintainer.

**Tests:** `test_strategies` "avoidance: a contour deeper than the flutes is not re-entered on its
lead-out (#403)", "avoidance: a hole deeper than the tool reaches is named (#402)"; `test_document`
"avoid / trim refuses a hole deeper than the drill reaches (#402)", "avoid / trim cuts a contour
down to the tool's reach, or refuses it (#403)" (tag `[reach]`).
