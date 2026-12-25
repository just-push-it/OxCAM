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

**A height inside the stock is used as set** (ADR-0013). A clearance or feed that is not the operation's
own default, or a finishing feed less than 1 mm off the part, is compared with the stock that is really
there (`left`). One inside it is said in a warning, with both diameters, and the rapids go there. The
operation's own default is said too where its rapids go through stock: a finish, a rough's profile
pass, a thread's run-up and the way in to an inside groove past a bar that sticks out in front of the
part, and the clearance along a bore that is narrower than it. Only
the moves from one plunge of a groove to the next stay above the stock, as far as the clearance lets
them. In a bore between diameter limits, the operation's own default clearance is narrowed where the
way in is narrower; one the user set is not.

**No row is ignored.** An offset of 0 is used as set, in front of a Z front too, and so is one inside the stock or the part, with a
warning. A stretch between diameter limits, and a finish without a Z front, start feeding where
the Feed says, its reference and Value included. Along Z a Value counts as its distance off the stock, on the radius. Pecks are
counted from the stock when the Feed leaves less air than its offset.
Compensation in control refuses a Feed on the part: it has no move to come on over.

**Roughing across Z** goes back in front of the part before its profile pass. It went there straight from
its last pass, through the shoulders between.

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
- The stock after a finish compensated in the control has the nose start at a limited Z front (Z back
  away from the chuck) as the control starts it, which can show a cut into a shoulder closer than the
  nose radius. The other end needs nothing (DL-0051).

**Earlier files.** `clearance` c becomes a clearance and a feed offset of 2c (c along Z), with its
formulas. A limited `z_range` becomes two values. Its passes used to stop at the part's end
whatever the range said: at its back, or at its front when they run away from the chuck, further by Past
back end, and with the nose's centre there when a finish is compensated in the computer. On opening, a
range that goes further is set to where they stopped. The part is needed for that, which is why it
happens in `Document::open`. A Z back with a formula f that is past the end becomes
`max(f, #part_min_z)`, less Past back end and that nose radius. A Z front becomes `min(f, #part_max_z)`,
plus them. Other formulas that read the old value,
the Z rows of a range that was not limited, or a clearance left at its default get the value (or
formula) they read, since no row holds it any more.

## Sources

None beyond DL-0020 and DL-0049.

## Deviations from sources

None.

## Correctness and tests

- `[sim][lathe][turning][heights]`: grooves from the whole and the remaining stock, outside and in
  a bore; roughing and finishing between diameters, outside and inside, cut to the limit and not
  past it; facing between two Z. Each toolpath is cut into the stock that is there and no rapid goes
  through it. A clearance off the part with the bar still standing is used as set, and warned of.
- The same tag: roughing across Z on a faced, stepped part, with no rapid through the shoulder.
- The same tag: every Clearance and Feed reference of every turning operation at several offsets, and
  every limit at places in the metal. No two cut alike unless a warning says that feeding starts at the
  clearance, and no rapid goes through the stock unless a warning says the height is inside it.
- `[document][lathe][heights]`: an operation saved with a Clearance, a Z range and formulas opens
  with the same moves, and its formulas keep their values through the next edit.
- Before and after, all operations of the lathe fixture projects as the version before saved them:
  every toolpath is the same, move for move, but grooving's and those of roughing across Z.
- GUI `gui.turning_heights`, `gui.turning_heights_face`: the rows are on the Heights tab, Stock on
  Settings, and the earlier parameters are gone.

## Known limitations

- Facing has no Feed row and no diameter limits: it reads along Z only, and feeds from its
  clearance radius.
- Stock standing outside a limit over 1 mm or less of a cut's length is taken for the skin on the
  shoulder the cut ends at, and does not refuse.
