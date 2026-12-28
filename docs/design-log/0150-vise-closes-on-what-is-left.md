# DL-0150: A vise in a later setup closes on what the earlier setups left

- **Status:** implemented (#615)
- **Module:** document (`Workholding`, `Simulate`, `Generate`, `Document`), view, apps/opencam-gui
- **Patent gate:** low; a measurement of the simulated stock
- **Author(s):** OxCAM contributors

## Problem

A mill setup with **From earlier setup** as its stock posed its vise around the box the first setup
started with (DL-0035). Once the sides were milled, the jaws were off the part by what had been cut
away, too low by what had been faced off, and parallels were not under the part. Fixture avoidance
and collision checks used the jaws there.

## Approach

`closesOnCarriedStock` says which setups this is for: a jaw holding, on a mill, with stock from an
earlier setup, and any setup that keeps the workholding of one (DL-0101).

`stockLeftByEarlierSetups` cuts the first setup's stock with the earlier setups' toolpaths, as rest
machining does (`carryEarlierSetups`), into three dexel grids along the vise's own axes. Behind a lathe
setup it takes that setup's simulated stock instead. Spacing is a 250th of the longest side, 0.1 to
2 mm. A dexel's ends are exact along its ray, so a flat side is found to the toolpath's own precision.

`closedOnWhatIsLeft` changes two things in the box the vise is posed around:

- its bottom is the lowest material left;
- its width across the jaws is that of the material from there up over the grip depth. Stock left
  wider above the jaws does not hold them open.

Along the jaws the box is unchanged, so the stock stays where it was in the vise.

An opening typed under **Manual** is used as typed (ADR-0013). The first jaw is against the stock, as it
was, so it moves with the stock's side.

**Kept and keyed.** The stock left is kept in the toolpath cache under the source setup's simulation
key. A toolpath in such a setup depends on the earlier operations through its vise, so its key takes in
their tools and holders, as for rest machining, and the sketches and workholdings their toolpaths
stay in and keep clear of, the machine a tilted one is checked against and a tailstock's centre. A WCS
origin measured on the vise is resolved again when an earlier operation, its pattern or a variable
changes, also when a formula changed the operation's value. That goes for one measured on a lathe's
chuck too.

**In the window.** Cutting the stock can wait for toolpaths, so the 3D view and the setup page do not:
they show the vise around the first block until a background job has it, then draw it again. The job,
generating and simulating work it out with their own cancel (`workOutCarriedStock`).

**The stock drawn.** The 3D view, the workholding window and rendered pictures draw the setup's stock
from the same dexels (`shownStockLeft`), as one see-through surface with a line along each sharp edge.
Around the first block, the jaws would go through it. Setups the vise rule does not cover still show
the first block.

## Limits

- Loose material counts: a ring or slug an earlier setup cut free but the simulation still has
  holds the jaws open if it is within the grip depth.
- A side left with cusps or steps is measured at its highest point within the grip depth, to the
  sampling.
- Generated soft jaws (DL-0145) stay where the part puts them. Chucks, dovetails and seats on a mill
  still use the first setup's stock.

## Alternatives considered

- Closing on the finished part: wrong wherever the earlier setup left stock.
- Closing on the widest point of what is left: the material still above the jaws, often the first
  setup's full block, would hold them open.

## Tests

`tests/unit/document/CarriedViseTest.cpp`.

## References

None; our own derivation from the simulation's stock model (DL-0012).
