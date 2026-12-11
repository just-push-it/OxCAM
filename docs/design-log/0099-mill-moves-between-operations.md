# DL-0099: A mill's moves between operations

- **Status:** implemented
- **Module:** libs/machine (`Link.hpp`: `operationLink`, `millMotion`, `toolPoseAt`), libs/post
  (`lower`), libs/sim (`checkMachineMotion`, `Collision::during`, `FixtureCollision::during`),
  libs/document (`OperationSimulation::millMotion`, the simulation cache, version 15),
  apps/opencam-gui (`SimulationPanel`)
- **Patent gate:** low (citation only). What a VMC does between two operations (M06 with its Z
  return, a Z return before the table turns, a rapid over the start and down) is how the
  machine runs the program OxCAM writes. The checks are DL-0037's sampled poses. Collisions are
  reported, never avoided.
- **Author(s):** OxCAM contributors

## Problem

When milling playback moved from one operation to the next, the tool, the table and a rotary
jumped to the next toolpath's start ([issue #66](https://github.com/just-push-it/OxCAM/issues/66)).
The machine moves there: it changes the tool at the tool change position, returns Z before the
table turns to a new index, rapids over the start and comes down. Those moves were not shown and
not checked for collisions. Lathes already had them (DL-0067, `LatheMotion`).

The maintainer's rule: with the same tool, the next toolpath goes on from where the last one
ended; with a tool change, the tool goes to the tool change position (machine Z home) and the
new tool comes in from there. Either way, the moves between operations are simulated.

## Findings

**How toolpaths end.** Every milling strategy ends with `retractTo(clearance)`: a rapid straight
up to its clearance height, or nothing when the tool is already at or above it (a drill's R plane
above clearance, a lift over a fixture). None ends at its retract height, at a cycle's R plane
below clearance, or at depth. A wrapped 4th-axis toolpath ends at its clearance radius, and an
operation with its own orientation at clearance along its tool axis. So with the same tool the
next operation starts from the last one's clearance height. No toolpath changes, and
`kToolpathRevision` stays.

**The program's link** (`post::lower`, before this change):

- a tool change: coolant and spindle off, `ToolChange` (`T.. M06`, which takes Z to the tool
  change position on a VMC), the work offset;
- a new index without a tool change: `HomeZ` (`G91 G28 Z0.` or `G53 Z0.`), the work offset if it
  changes, `Index`;
- a rapid over the start in X and Y, the spindle on, and `ToolLength` (`G43 H.. Z..`) after a tool
  change (or with tool centre point control), else a rapid down in Z.

**The one unsafe case.** With the same tool and index, the rapid over the start ran at the height
the last toolpath ended at. When the next operation's start is higher (its clearance is higher,
for a taller feature or a fixture its heights clear), that rapid crossed lower than the next
operation's own rapid level.

## Approach

**One description, two users.** `machine::operationLink(from, to, rules)` gives the steps between
two operations, in program order: `HomeZ`, `ToolChange`, `WorkOffset`, `Index`, `Rapid` (with the
coordinates that stay unset as NaN) and `ToolLength`. `post::lower` writes them as NC
instructions, with the spindle, coolant, live tool and work offset where they were before. The
simulation turns the same steps into machine motion (`machine::millMotion`). The lathe's rules
(turret home before an index at home, along Z first unless `approachOutFirst`, DL-0067) are in it
too, so the post has one link for every machine.

**The link fix.** With the same tool and no Z return, when the next start is higher than where
the last toolpath ended, the tool first rises to the start's height, then goes across, then down
(nothing to go down). So it never crosses lower than either operation's rapid level. This changes
the NC program only in that case; no toolpath changes.

**The motion** (`MillMotion`), in machine axes from where the last operation left the machine:

- `ToolChange`: Z to machine Z home (`homeZ`: the Z axis's upper limit, machine Z0 on the
  bundled mills), then the tools swap there at once (a step of no time; #172).
  `toolFrom` marks the first step with the new tool.
- `HomeZ`: Z to machine Z home.
- `Index`: the rotary axes turn to the next operation's start; the linear axes stay.
- `Rapid` and `ToolLength`: the linear axes the step sets go to where the next toolpath's start
  puts them (`positionFor` with the next tool's gauge length); the others stay.
- The program's start is at the tool change position over the first operation's start: Z home,
  X and Y of the start. The machine's home in X and Y is not known, and going there first would
  show a move the program does not make.

Program positions on a mill are the machine's linear axes up to the work offset and the tool
length, which do not change without a tool change, so the simulation gives `operationLink` the
machine positions of the last end and the next start. On machines with rotary axes every
operation has an index (the post's jobs do too: `0` when it has none), and a new one is a
difference in the rotary positions.

Each step's time is its slowest axis at its rate: `Axis::maxRate`, else the machine's rapid
rate, else `toolpath::MachineLimits`'s; rotary axes in degrees. The tool swap takes no time in
the playback: the machine's `toolChangeTime` is for cycle time estimates, where a setup's total
adds it once per tool change of its program (`document::toolChangeEstimate`, #172).

**Checks.** The moves are checked against the stock as the operation before left it, the
fixtures and the machine:

- the machine: `sim::checkMachineMotion` samples each step (every `step` of linear travel or
  `angleStep` of rotary motion) and checks the same pairs as `checkMachine`, which now shares its
  pose check. Each step is checked with the tool in the spindle then.
- the tool against the stock and the fixtures: the tool tip and axis at the sampled positions
  (`toolPoseAt`, the inverse of `positionFor`) make a toolpath of rapids, run through
  `simulateToolpath` (on a copy: it reports, it does not cut) and `checkFixtures`.

Collisions found there carry `during`, the step's name ("the rapid", "the tool change", "Z home",
"the index", "the approach"), and move 0. They are listed first in the operation's collisions,
and the simulation panel says "in <step> before its first move".

**Playback.** `SimulationPanel` plays the steps before the operation's first move, as it does a
lathe's: the time before the first move is the steps' duration, the axes at a time are
`MillMotion::at`, the tool tip is `toolPoseAt` of them, and the tool drawn is the last
operation's until the change. The machine view moves the head, the table and the rotary with
them. `oxcam-gui-test --sim-between <seconds>` shows a time in those moves.

**Cache.** `OperationSimulation::millMotion` and the collisions' `during` are stored;
`kSimulationCacheVersion` is 15.

## Sources

- DL-0037 (machine models, sampled machine checks) and DL-0067 (a lathe's moves between
  operations), this repository.
- FANUC and Haas operator manuals on M06, G28 and G43: the tool change returns Z to the tool
  change position, and G43 applies the tool length on the move that names it. (Already the basis
  of the posts, `libs/post/js/fanuc.js`, `data/posts/haas-classic-mill.js`.)

## Deviations from sources

The simulation follows OxCAM's NC program, not a post's own changes to it: a post may change its
output (ADR-0004 amendment), and a post that moves differently between operations is not shown.
The machine moves in straight lines in its axes for a rapid; a machine whose G0 moves each axis at
its own rate ("dog-leg") takes another path at the same end points.

## Correctness and tests

- `tests/unit/machine/LinkTest.cpp`: the steps for the first operation, the same tool (lower and
  higher start), a tool change, a new index with and without one, a lathe's turret home and
  approach; the motion's positions, durations and tool change, a 4th axis turning after Z home;
  `toolPoseAt` inverting `positionFor`.
- `tests/unit/post/PostTest.cpp`: the program rises before going across to a higher start, and
  back-plots onto the toolpaths.
- `tests/unit/document/MillLinkTest.cpp`: for four operations with two tools, the simulation's
  steps are the program's (`lowerSetup`), end on the toolpath's start and start where the last
  toolpath ended; they come back from the cache. A rapid across the stock between two operations
  is reported with `during`.
- `tests/unit/sim/MachineCheckTest.cpp`: the spindle nose reaching the part on a move between
  operations is reported, with its step.
- GUI: `gui.simulation_between_up` and `gui.simulation_between_down` show the sample project in
  the moves before the pocket: the facing tool just after it starts up to the tool change
  position, and the pocket's tool coming down to its start.
- The fixture posts' golden programs do not change.

## Known limitations

- A machine whose tool change position is not its Z axis's upper limit (a G30 second reference)
  is not described by the machine file; the simulation uses the upper limit.
- On 5-axis head machines the rapids between operations go straight in machine axes, as the
  program's do; a post that orients the head differently between operations is not shown.
