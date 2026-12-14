# DL-0119: Strategies that work on the in-process stock

- **Status:** implemented (#200: declaration, one provider, setup-order generation in the GUI);
  the dispatch table is staged for a later change
- **Module:** libs/strategies (`StrategyInfo`, rest parameters), libs/document (`Generate`),
  apps/opencam-gui (job queue, operation states)
- **Patent gate:** low; ordering work by its dependencies is generic
- **Author(s):** OxCAM contributors

## Problem

Rest machining (DL-0013) grew one strategy at a time. Each of 2D pocket, Adaptive roughing,
Parallel, Contour, Pencil, Steep and shallow and Flat area had its own copy of the three rest
parameters and its own branch in `generateIn` that called `stockBeforeOperation`, so a new
stock-dependent strategy meant another copy, and the GUI did not know which operations needed
the stock. It generated a setup's operations in whatever order the jobs were queued. A rest
operation started while an earlier operation was still being generated would cut that
operation's old toolpath's stock, or wait inside `stockBeforeOperation` regenerating it with the
operation shown as plain "generating" (#200).

## Approach

**Declaration.** `StrategyInfo::restMachining` says a strategy can work on the stock the
operations before it leave. `strategies::usesStockBefore(info, values)` says this operation does
(the flag, with `rest_machining` on). Nothing else asks the strategy id.

**Parameters, once.** `restParams(what, minThickness)` builds the group (`rest_machining`,
`rest_resolution`, `rest_min_thickness`); `finishStrategies` adds it to each declaring strategy
at its place in the form and sets the flag. Labels, ranges and help are the same everywhere; the
help of the switch names what the strategy clears. 2D pocket keeps its thinner 0.02 mm minimum
(the others 0.05), so saved projects and toolpaths do not change. A test walks `strategies()`
and checks the flag matches the group, and the group matches across strategies.

**One provider.** `generateIn` asks `restStockFor(doc, setup, op)` once, before the dispatch:
the stock before the operation in its frame at its `rest_resolution` (`stockBeforeOperation`,
resuming from the last unchanged operation, #198), its minimum thickness, and its warnings, which
are added to the toolpath once. Strategies receive the stock; none calls `stockBeforeOperation`.
Progress is split between the stock and the cut. On a lathe the stock comes from the lathe
simulation as before (DL-0043): `dependsOnStockBefore(doc, setup, op)` is the one place that
says an operation's toolpath depends on the operations before it.

**Order.** `dependsOnStockBefore` drives the order everywhere:

- GUI: the job queue is kept in setup order; a job whose earlier, enabled operations are still
  pending waits. It has its own state, *Waiting for the in-process stock* (an hourglass), with a
  tooltip naming the operations it waits for. An edit re-queues from the first affected
  operation (the key of a stock-dependent operation includes the operations before it, so they
  are queued with it) and the waiting ones start again behind it. The waiting operation's old
  toolpath is hidden, as for any pending operation: it was cut on stock that has changed.
- Document layer (CLI, MCP, Python): generation already walks a setup in order and each rest
  operation reads the earlier toolpaths from the cache, so it gets the same stock.

## Alternatives considered

**A strategy base class** (`virtual generate(ctx, stock)`), with the stock-dependent ones
deriving from a `RestStrategy`. `StrategyInfo` and the parameter registry live in
libs/strategies, which cannot depend on libs/document where the stock is built; a class
hierarchy would need a second registry of generator objects next to `strategies()`, or the
strategy library to know about documents. Rejected.

**A table of generator functions** keyed by strategy id, each taking a context that carries the
optional stock, replacing the `if (op.type == ...)` chain in `generateIn`. Chosen as the
direction: the declaration and the provider are in place, so the table is a mechanical refactor
of the dispatch and is staged for a later change to keep this one reviewable. Stock handling is
already single-sourced.

**Let each rest operation wait inside generation** (as before). It hides the dependency from the
user and from the queue, and can cut on a toolpath that is about to be replaced.

## Limitations

- A setup's operations after a waiting one that do not depend on the stock are not held: they
  are generated in setup order but do not wait.
- Operations in later setups that carry the stock from this one are ordered by setup, not
  waited on across setups.

## Sharing with the displayed in-process stock (#240)

The GUI works out every setup's in-process stock in the background (#240) for display, and rest
machining works out its own (`stockBeforeOperation`). They simulate the same toolpaths, so we
checked whether one can take the other's work. For now they share nothing:

- **Rest stock from the display stock.** It would match only in a narrow case: the setup's own
  stock (not one carried from an earlier setup), the operation in the setup's frame (no
  orientation), `rest_resolution` and the simulation's ray spacing both automatic (or equal), and
  no probe among the earlier operations. Even then the stocks are built differently. The display
  uses tri-dexels and resamples an earlier setup's final stock (`sim::resampleStock`). The rest
  stock uses Z dexels only, re-cuts the earlier setups on its own grid (`carryEarlierSetups`)
  and runs a probe with no trigger allowance. A toolpath built on a different stock can change,
  so this needs a check that the two give the same Z dexels bit for bit, and a
  `kToolpathRevision` bump if any toolpath moves. The timing also works against it: generation
  comes first, and the display stock of a setup starts only once its toolpaths are generated,
  so it is rarely there when a rest operation needs it.
- **Display stock from the rest checkpoints.** These hold Z dexels only, with no collisions,
  machine moves or tool shapes. The display needs tri-dexels for its walls and the collision
  results for its list, so it would have to simulate the operations again anyway.

What would make sharing worth it: a single-dexel view of a tri-dexel stock that is proven
identical on the Z grid, used by `stockBeforeOperation` when frame, resolution and source match,
and only after the display stock of those operations is complete.
