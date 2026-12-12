# DL-0121: Toolpath patterns

- **Status:** implemented (#220)
- **Module:** libs/document (`Patterns`, `Generate`, `Simulate`, `PostSetup`, the folder
  commands), libs/toolpath (`FixtureHit`), apps/opencam-gui (project tree, folder panel, view)
- **Patent gate:** low; rigid copies of a toolpath, as CAD patterns copy features
- **Author(s):** OxCAM contributors

## Problem

A part often has the same feature several times: a row of slots, a grid of pockets, a bolt
circle, flats all round a shaft. Machining each one needs an operation per feature, or a
selection that names every one and a strategy that orders them as the user wants. A pattern
folder (#220) machines its operations at every instance of a linear or circular pattern, the way
a CAD pattern copies a feature.

Inputs: a folder (#194) with a pattern. Linear: one or two directions, each a WCS axis or a
picked straight edge or flat face (its normal), with a flip, a count and a spacing between
neighbours or from the first to the last. Circular: an axis (the setup's Z through a centre, the
4th axis, or a picked cylindrical face or circular edge), a count, and an angle between
neighbours or a total with equal spacing, clockwise or anticlockwise. Both: instances to skip
and the order (by operation or by instance). Pattern folders nest.

Outputs: every consumer of a setup's toolpaths (simulation, in-process stock, checks, posting,
view) sees each operation at every instance, in the folder's order. Instance 1 is the operations
as they are and is always machined.

Invariants:

- **ADR-0004.** A copy is the same moves in another place: its feeds, speeds, coolant and tool
  are the operation's, as shown. A pattern never adds, scales or changes one.
- **One generation per operation.** The toolpath is generated once, at instance 1. Copies are
  `toolpath::transformed` by the instance's rigid transform in the setup's WCS.
- **The tree is still the order.** `Setup::operations` stays in tree order (`normalizeFolders`),
  so a folder's operations are one contiguous block. The machining order is that block expanded:
  `machiningSteps(doc, setup)` is the one place it comes from.

## Approach

**Model.** `OperationFolder::pattern` is an optional `OperationPattern`; without it a folder is a
plain folder. Picked directions and axes are `ShapeRef`s, found again on the model as other
picks are (DL-0005). The file stores the pattern with its folder (`project.v3`'s
`operationFolder.pattern`); files without patterns read and write as before.

**Instances.** Linear instance `i + j * count1 + 1` is `i` steps along direction 1 and `j` along
direction 2 (direction 1 first, as CAD patterns number them). The step is the spacing, or the
total divided by `count - 1`. Circular instance `k + 1` is turned `k` steps about the axis; the
step is the angle, or with equal spacing the total divided by `count` when it is a whole turn
(the last instance would land on the first) and by `count - 1` otherwise. Anticlockwise is
positive about the axis by the right-hand rule, so "seen from the axis's positive end, looking
back along it" (from above for the setup's Z). `patternInstances(pattern, axes)` is pure
arithmetic on resolved axes; `patternAxes(doc, setup, pattern)` resolves the picks into the WCS.

**Order.** `machiningSteps` walks the setup's tree (`setupTree`). A plain folder's steps are its
items' steps. A pattern folder's inner steps are expanded over its instances:

- *by instance:* every inner step at instance 1, then every inner step at instance 2, ...;
- *by operation:* each run of one operation's consecutive inner steps at every instance, then the
  next run. An operation keeps its tool for all its instances, so there are fewer tool changes.

The transform of a nested step is the outer instance's after the inner one's: the outer pattern
moves the inner pattern's instances. A step carries the instance it is at in each folder
(outermost first, for messages: "instance 2 of 'Grid', 3 of 'Bolt circle'") and its place among
the operation's copies (`patternCopies`, outermost-major), which the fixture hits are keyed by.

**Toolpath key.** Plain folders are out of `toolpathInputKey`: they only group operations in the
tree (#219). An operation inside pattern folders adds their patterns to its key, because its
cached toolpath carries the checks of its copies (below). Operations whose stock depends on the
operations before them (rest machining, lathes) add the patterns of those operations: the stock
holds their copies. Changing a pattern's count changes the keys of its own operations and of the
stock-dependent operations after them, and no other.

**Checks on every copy.** After an operation inside a pattern is generated, each copy (instance 2
on) is checked against the setup's fixtures and workholding (fixture clearance) and the part
(holder clearance, DL-0114) with `sim::checkFixtures`, as multi-axis toolpaths are. A copy cannot
be trimmed around a clamp the way instance 1 is: it is the same moves. What a copy reaches is
kept in the toolpath's `fixtureHits` with `FixtureHit::copy` (its place among the copies) and
`instance` (its name), its position as at instance 1, so it moves with the copy. Messages name the
instance. With Collision detection *Fail* a hit refuses the operation, naming the instance; with
*Avoid* a contact refuses posting, as a multi-axis toolpath's does (DL-0106). The machine's travel
limits are checked where they always are: each copy is solved for the machine when posted and
simulated.

**4th axis (maintainer's answer 1).** A circular pattern about the rotary axis indexes A: each copy
keeps the operation's toolpath in its own frame and gets the frame turned by the instance
(`frameInTable = wcsInTable * T * operationFrame`), with its own index (`machine::indexSolution`),
as an operation with a tool orientation of its own is posted (DL-0019). Arcs and canned cycles
stay as they are. A copy whose tool axis the machine cannot reach is refused, naming the
instance. Copies that keep the tool axis (a pattern about or along the setup's Z) on an operation
without an orientation are ordinary moves in the setup's WCS. An operation with a work offset of
its own cannot be patterned off its frame: the offset is measured at one origin and index.

**Stock-dependent operations (maintainer's answer 2).** A rest machining operation inside a pattern
is generated once, on the in-process stock before its instance 1, and the copies reuse that
toolpath. That is right as long as every instance starts from the same stock, which holds while
the instances do not reach into one another. So the cut points of the toolpath (feed moves,
sampled) are placed at every instance, and if two instances come within a tool diameter of each
other the operation is refused, naming the two instances: "move it out of the pattern or space
the instances further apart".

**Lathes (maintainer's answer 3).** Patterns are for mills for now: `folder.add` and `folder.set`
refuse a pattern in a lathe setup, the GUI does not offer one, and generation refuses a pattern
folder that ended up on a lathe (a folder moved to a lathe setup). Circular patterns of live-tool
operations about C are a follow-up.

**Stock and simulation.** `stockBeforeOperation` and `simulateSetup` walk `machiningSteps`. Each
step is an `OperationSimulation` of its own (with the instance it is at), so the stock is cut at
every instance in the folder's order, the comparison with the part sees all of them (gouges at a
copy included), and collisions are found on each copy. `stockInputKeys` follow the steps, so a
change to a pattern resumes the simulation from the first step it changes.

**Posting.** `lowerSetup` posts every step as a job of its own, named "<operation> (instance n)"
for the copies, as ordinary moves (posts are exempt from ADR-0004 and may make subprograms or work
offsets of them). Tool changes follow the order: by operation, an operation's copies run on one
tool.

**GUI.** The setup's menu has **New Pattern Folder**, an operation's **Group in Pattern** and a
folder's **Make Pattern** / **Make Plain Folder** (none on a lathe). A pattern folder has its own
icon and its pattern's summary in the tree. Its page edits the pattern (type, directions or axis
with Pick, count, spacing or angle, skipped instances typed as numbers, order), each change one
undo step, checked as `folder.set` checks it. The 3D view draws an operation's copies fainter
than instance 1, with the fixture hits found at each copy where it is. The tree's times count an
operation once per instance, and its tool changes follow `machiningSteps`.

**Agent API.** `folder.add` takes `pattern`; `folder.set` changes a folder's name and pattern
(what is given changes; `{}` makes it plain). `describe_command` documents the pattern's form,
`setup.get` shows it in the tree with its summary.

## Sources

- Common CAD practice for rectangular and circular feature patterns (count, spacing or extent,
  equal spacing over a total angle, skipped instances); no specific publication.

## Deviations from sources

- CAD patterns recompute each copy against the model. Here a copy is the instance-1 toolpath
  moved: an instance whose geometry differs (a hole that is shallower at one place) is not
  followed. The user skips that instance and machines it on its own.

## Correctness and tests

`tests/unit/document/PatternsTest.cpp`:

- Instance transforms of linear patterns in one direction and two (numbering, flip, total
  spacing, skipped instances) and of circular ones (equal spacing all round and over a total
  angle, a set angle, clockwise, about the 4th axis).
- Values that make no pattern are refused; commands change only what is given; the file reads
  back what it wrote; lathes refuse patterns.
- The machining order by operation and by instance, with skipped instances and nested patterns;
  each step's place among its operation's copies.
- Keys: a plain folder changes no key; changing a pattern's count changes only its operations'.
- Posted G-code at every instance in both orders; a copy reaching a clamp is reported naming the
  instance; a rest machining operation whose instances overlap is refused.

## Known limitations

- A copy is not re-planned around fixtures (Avoid / trim): it is checked and reported, never
  trimmed.
- The overlap test for stock-dependent operations is conservative (a tool diameter between cut
  points), so closely spaced instances that do not really overlap can be refused.
- Lathe patterns (C) are not offered.
- Instances to skip are typed on the folder's page; they cannot be picked in the 3D view yet.
