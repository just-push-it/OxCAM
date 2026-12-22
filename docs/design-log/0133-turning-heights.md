# DL-0133: Turning's Heights tab, diameter limits, and whole or remaining stock

- **Status:** implemented
- **Module:** libs/strategies (`Turning.hpp`: `TurnFrom`, `TurnLimits`, `turnLimits`,
  `turnWorksOnStockLeft`, `turnReadsStockLeft`, `adoptTurningHeights`; `ParamDef::defaultFrom`),
  libs/document (generation, opening earlier files)
- **Patent gate:** low (citation only). Reference planes and limits on the classic lathe cycles of
  DL-0020; no new way of cutting.
- **Author(s):** OxCAM contributors

## Problem

A turning operation had one height-like setting, an air gap. Which stock it was measured from was
built in: finishing and grooving, and roughing with a Z range, started from what earlier operations
left, the rest from the setup's stock (#418). The user could neither see nor change that, and
nothing could stop an operation at a diameter. Issue #449 asks for rows as on the milling Heights
tab and for the stock to be a choice.

## Approach

**Parameters.** Each row is two strategy parameters, `<row>_from` and `<row>_offset`, for clearance,
feed, outer, inner, z_front and z_back, and `stock` is `whole` or `remaining`. Being ordinary
`ParamDef`s they are saved, keyed, usable in formulas and shown by the same code as the others.
With `value` the offset is the position itself.

Clearance, feed and the limits are diameters: the reader halves them, and nothing else does. The
heights of facing and of face grooves are distances along Z and are not halved.

**Defaults that follow another parameter.** `ParamDef::defaultFrom` gives a default from the
operation's other values, read through `StrategyInfo::withDefaults` by the reader and the
editors alike, so what is shown is what is used. The clearance and the feed follow the Stock.
Finishing's feed is off the part, and so is the clearance in finished and threaded bores. Roughing
defaults to the remaining stock while its Z front or back is limited. These are the choices that
were built in, written down. Only grooving's default changed, to the whole stock.

**References.** `TurnGeometry` carries the setup's stock with the earlier holes (`whole`), what the
earlier operations left (`left`) and which one the operation starts from (`stock`).

- Outside, a reference is an outside diameter. Inside it is a bore: the narrowest as far in as the
  operation cuts, so the solid bottom of a blind bore does not count. Heights are kept with "out of the cut" as up, a bore's radii negative, so one set of
  comparisons serves both.
- The feed off the remaining stock is measured where each plunge is, not over the whole bar.
- In front of the part, a height off a reference is the same distance off that reference's
  front along Z.

**Rapids stay out of the stock.** A clearance or feed that is not the operation's own default is
compared with the stock that is really there (`left`). One inside it is moved 1 mm out of it, with a
warning naming both diameters. The operation's own default is off the stock by construction and is
not compared, except in front of the part, between diameter limits, and for inside threading, whose
clearance is off the finished bore.

**No row is ignored.** An offset of 0 is used as set, and one inside the stock or the part is moved out
with a warning. A stretch between diameter limits, and a finish without a Z front, start feeding where
the Feed says, its reference and Value included. Along Z a Value counts as its distance off the stock, on the radius. Pecks are
counted from the stock when the Feed leaves less air than its offset.
Compensation in control refuses a Feed on the part: it has no move to come on over.

**A bar in front of the part.** The part's front was taken for the stock's front. With the bar standing
further out, not faced yet, rapids went through it, in 0.5.3 too. Finishing, roughing, threading and
inside grooves now look at what is left there, so their toolpaths depend on the operations before them:

- Finishing starts feeding in front of the bar when what is left of it is in the way, with a
  warning naming the Feed that moved. When at most 1 mm stands over the pass, as after roughing, it
  comes down on to the bar at the Feed as set and feeds through that: a bar held on a tailstock
  centre always stands in front, and there is no room for the tool there.
- Roughing's profile pass feeds through what its passes along Z left standing in front.
- Roughing across Z goes back in front of the part before its profile pass; it went there straight
  from its last pass, through the shoulders between.
- Inside work goes into the bore and out of it along Z, from in front of the bar.
- Threading warns when stock stands where its run-up starts, as it does for the part. The run-up is
  the user's, and it is not moved.

**Limits.** An unset limit (its default reference with offset 0) is absent, and the code path is the
one from before.

- Roughing clips its material to the diameters and levels from the outer limit (from the inner one
  in a bore).
- A profile pass, and finishing, keep the stretches of the pass between the limits. Each
  stretch is entered across the radius from above the stock there, and left as a whole pass is.
- Grooving keeps the insert between the Z limits and its floor above the inner limit.
- A limit that would send the tool under stock standing outside it refuses. The alternative,
  cutting that stock anyway, would ignore the limit.
- A Z back behind the part's end is cut to, up to the chuck. Past back end applies while Z back is
  not set.

**Earlier files.** `clearance` c becomes a clearance and a feed offset of 2c (c along Z), with its
formulas. A limited `z_range` becomes two values. Its passes used to stop at the part's back end
whatever the Z back said, so on opening a Z back further than that is set to where they stopped. The
part is needed for that, which is why it happens in `Document::open`. A Z back with a formula f that is
past the end becomes `max(f, #part_min_z)`, less Past back end. Other formulas that read the old Z back,
the Z rows of a range that was not limited, or a clearance left at its default get the value (or
formula) they read, since no row holds it any more.

## Sources

None beyond DL-0020 and DL-0049.

## Deviations from sources

None.

## Correctness and tests

- `[sim][lathe][turning][heights]`: grooves from the whole and the remaining stock, outside and in
  a bore; roughing and finishing between diameters, outside and inside, cut to the limit and not
  past it; facing between two Z; a clearance off the part with the bar still standing. Each
  toolpath is cut into the stock that is there and no rapid goes through it.
- The same tag: with the bar 6 mm in front of the part, finishing, roughing and grooving, outside
  and in a bore, cut into the stock with no rapid through it.
- The same tag: every Clearance and Feed reference of every turning operation at several offsets, and
  every limit at places in the metal. No two cut alike unless a warning says the height was moved, and
  no rapid goes through the stock.
- `[document][lathe][heights]`: an operation saved with a Clearance, a Z range and formulas opens
  with the same moves, and its formulas keep their values through the next edit.
- Before and after, all operations of the lathe fixture projects as the version before saved them:
  every toolpath but grooving's is the same, move for move.
- GUI `gui.turning_heights`, `gui.turning_heights_face`: the rows are on the Heights tab, Stock on
  Settings, and the earlier parameters are gone.

## Known limitations

- Facing has no Feed row and no diameter limits: it reads along Z only, and feeds from its
  clearance radius.
- Stock standing outside a limit over 1 mm or less of a cut's length is taken for the skin on the
  shoulder the cut ends at, and does not refuse.
