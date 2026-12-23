# DL-0094: Vertical leads, and leads on 3D finishing

- **Status:** implemented
- **Module:** libs/strategies (`Leads.hpp`/`Leads.cpp`: the shared lead builder; `contour` in
  `Contour.cpp`, `chamfer`; `parallelFinish`, `waterline`, `contourFinish` in `Surface.cpp`;
  `pencilFinish`; `steepShallowFinish`), libs/document (`kToolpathRevision` 27)
- **Patent gate:** low (citation only); tangent arc leads in a horizontal or a vertical plane are
  standard machining practice
- **Author(s):** OxCAM contributors

## Problem

The maintainer asked for smooth entries and exits on most toolpaths, so the tool never rapids or
plunges down into the stock where it starts a cut, and leaves no mark where it ends one:

- **2D contour** (DL-0008) and **chamfer** (DL-0014, which runs the contour kernel) came on to the
  wall along a horizontal quarter arc, but the tool plunged straight down to the level at the
  arc's start, and went straight up after the lead-out.
- **3D finishing** (parallel and waterline, DL-0017; contour, DL-0033; pencil and steep and
  shallow, DL-0082) came straight down at the plunge feed on to the start of each pass and went
  straight up off its end: a dwell mark where it lands on the finished surface, another where it
  lifts.

This entry adds a **vertical lead-in** (a quarter arc in a vertical plane that sweeps the tool
down on to the start, tangentially) and a **vertical lead-out** (the mirror, rising off the end)
to contour and chamfer, beyond their horizontal arcs; and to the 3D finishes a vertical lead-in,
a **horizontal lead-out** (a quarter arc turning off the pass sideways) and a vertical lead-out,
plus a horizontal lead-in on the constant-Z loops of waterline and contour finishing.

3D roughing, facing, flat area finishing and pocketing get their leads in a later change.

Invariants:

- Every lead move is at the lead feed (`FeedClass::LeadIn`/`LeadOut` at `Feeds::lead`: the cutting
  preset's lead feed or the operation's own); the straight descent above a vertical lead-in is at
  the plunge feed. No feed is derived or scaled (ADR-0004). A lead at a lead feed of 0 refuses to
  generate, naming the lead feed (as before, DL-0008).
- No lead cuts into the part: on a 2D contour each lead stays in the tool centre's allowed area; on
  a 3D pass each lead stays on or above the drop-cutter surface of the tool (with its allowance).
- The tool never comes down by rapid into the material: the rapid stops at the strategy's own
  rapid height above the lead's start (or at the lead's start, when that is higher), and the rest
  is fed.

## Approach

### The lead builder

One builder (`detail::leadInPieces`, `leadOutPieces`, `enterByLead`, `leaveByLead`) serves every
strategy. A cut's end is its point *s*, the unit plan direction of travel *t* there, the unit
plan side *n* the horizontal arcs turn towards (the air side, across *t*), and the slope β of the
cut there (3D passes). A lead is up to three pieces, each left out at size 0:

- **Horizontal arc**, radius *a*: centre *c = s + a n*. The lead-in runs from *c − a T* to *s*,
  the lead-out from *s* to *c + a T*, each a quarter turn about the axis *T × n*. *T* is the
  cut's direction: *t* on a level cut, so the arc is in the XY plane and goes out as an XY arc
  (G2/G3). Where a 3D pass rises at its end (lead-out) or comes down at its start (lead-in), *T*
  is tilted by that slope, so the arc turns off sideways in the plane of the pass's direction and
  the side instead of digging into the slope ahead. A level arc at the end of a pass going 30°
  uphill cuts into the surface at once.
- **Line**, length *l*, beyond the arc along *n* (contour's lead line, as before).
- **Vertical arc**, radius *v*, at the lead's outer end *p*, in the vertical plane of the
  direction *d* the lead travels there (*−n* coming in over an arc, *n* going out; *t* where there
  is no arc). The lead-in's arc ends at *p* travelling along *d*, coming from where it travels
  straight down, *v* back and up. Where it meets the cut directly and the cut comes down there
  (β < 0), it ends along the cut's direction: it sweeps π/2 + β about *d × Z*, its centre on the
  normal to that direction, so it does not cut into the slope behind the start. The lead-out
  mirrors it, sweeping π/2 − β up from a cut that rises (β > 0).

Arcs not in the XY plane go out as lines within the chord tolerance. The smoothing (DL-0032)
makes the ones in the XZ and YZ planes arcs again (G18/G19). A wall along X or Y can be fitted a hair
off square (0.0006° was seen), which left its vertical arcs out of those planes by 0.0001 mm and output
as about 28 lines (#547). So where *d* along X or Y itself moves the arc by less than 0.001 mm, it runs
along that axis. *p* stays, and so does every other move. Contour's horizontal leads come out
exactly as before.

**Entry.** `enterByLead` rapids across at the retract height to above the lead's first point,
down to the strategy's rapid height there (never below that point), at the plunge feed straight
down to the point where it is lower, then along the lead at the lead feed. **Exit.**
`leaveByLead` runs the lead-out at the lead feed; the strategy then retracts as before.

### Fitting a lead (gouge safety)

Each lead is checked at points along its pieces: at least 12 on an arc and 4 on a line, at most
the strategy's sample spacing apart, leaving out *s* itself. *s* is the cut's point and lies
exactly on the boundary. A lead that fails is halved, at most four times (DL-0008's rule); if it
still fails, that piece is left out and the toolpath gets a warning, once per kind. The
horizontal arc is fitted first, then the vertical arc beyond it.

- **2D contour.** The test is the tool centre's allowed area, as for the horizontal leads
  (DL-0008), which keep their joint fit: one radius for the lead-in and the lead-out. With no lead
  arc the vertical arcs run along the path's own line, on the allowed area's edge, so their points
  are tested 4 chord tolerances towards the air. The tabs (DL-0080) keep clear of the start by the
  vertical leads too where there is no lead arc.
- **3D finishing.** The test is the drop-cutter surface the strategy already samples: a point is
  clear when it is at or above the tool tip's height there (with the allowance) less 1e-6 mm.
  The lead-out of a pass across the surface (parallel, pencil), which has no air side, tries both
  sides and turns to the one that fits the larger arc. Parallel passes prefer the side of the
  lines cut before.

### Rapid heights

- **2D contour.** The first level's rapid stops at the stock's top plus the feed height. A
  deeper level's stops at the level above plus its vertical lead radius plus the feed height
  (capped at the first level's). That is where the level above's vertical lead started, so the
  column above is clear. The straight feed down from there to the lead's top is the level's step
  down, at the plunge feed: the same plunge as before, now at the outer end of the leads instead
  of on the arc's start.
- **Parallel, waterline, pencil:** from the retract height, as before ("roughing may have left
  steps"). **Contour finishing:** the rapid stops the feed height above the lead's first point,
  which its fit has checked is above the surface. Steep and shallow finishing's raising of those
  rapids to the retract height (DL-0082) still applies.

### Where the leads go

- **Contour, chamfer:** each loop at each level: vertical lead-in, line, horizontal arc, the
  loop, horizontal arc, line, vertical lead-out. None with compensation in control: the control
  must start compensation on a straight move in the plane (DL-0008), and the editor hides the
  vertical leads then.
- **Waterline:** every loop is entered from above: horizontal lead-in from the air side (the left
  of a climb loop, the right of a conventional one), vertical lead-in above it; lead-out the
  mirror. The horizontal lead-in is what lets the vertical one fit inside pockets: a vertical arc
  along a loop's tangent cuts into a concave wall at once.
- **Contour finishing:** the same, where it retracts. A level linked down to the next one along
  the surface gets no lead there.
- **Parallel:** vertical lead-in on to each run entered from above, lead-out off each run before a
  retract. Zig-zag step-overs along the surface get none.
- **Pencil:** as parallel, along each pass's direction.
- **Steep and shallow:** its steep passes are waterline or contour finishing's and its shallow
  ones parallel finishing's, with its own lead settings.
- **5-axis finishing** runs parallel finishing's pattern without leads (unchanged).
- **Wrapped contour** keeps its own leads, unchanged: it is not built on the shared builder.

### Parameters

All lengths, with defaults only in their `ParamDef`s, read with `ParamReader` (ADR-0004), shown
in the editor from the operation's tool while not set (`toolDefault`), 0 = that lead off:

| Key | Label | Unset | Operations |
| --- | --- | --- | --- |
| `vertical_lead_in` | Vertical lead-in radius | `kVerticalLeadShare` (½) D | contour, chamfer, 3D finishes |
| `vertical_lead_out` | Vertical lead-out radius | ½ D | contour, chamfer, 3D finishes |
| `lead_in_radius` | Horizontal lead-in radius | `kContourLeadShare` (½) D | waterline, contour finishing, steep and shallow |
| `lead_out_radius` | Horizontal lead-out radius | ½ D | 3D finishes |

Contour and chamfer keep `lead_radius` and `lead_length` for their horizontal leads.

## Sources

- P. Smid, *CNC Programming Handbook*, Industrial Press.
  General reference for tangential approach and departure moves and for starting cutter
  compensation on a linear move.

## Deviations from sources

The handbook describes tangent arc approaches in the plane of the contour. The vertical-plane
arcs, their tilt to a 3D pass's slope, and the fit by halving against the drop-cutter surface
are this project's own, in the same spirit.

## Correctness and tests

`tests/unit/strategies/StrategiesTest.cpp` (tag `[leads]`):

- "contour: vertical leads": by default each level's entry is a straight plunge down to the top
  of its vertical lead-in (a lead radius above the level), every rapid stays at or above the
  stock's top plus the feed height, the lead-in only descends and the lead-out only rises, both
  at the lead feed, each a vertical arc of the lead radius meeting the horizontal arc level and
  ending vertical; no point is inside the part. 0 turns each off; compensation in control has
  none; straight on with tabs, the leads run along the loop and the tabs stay uncut.
- "contour: a vertical lead within a micron of square is one arc": a block turned by up to 0.0003
  radians has one arc in and one out; from 0.0004 on its 3 mm leads follow the wall, as lines.
- "contour: a vertical lead that does not fit is shrunk, else removed with a warning": inside a
  pocket, straight on, 2 mm from a corner the lead-in is halved to fit; 0.2 mm from it, it is
  removed with the warning and the tool plunges at the start, while the lead-out ahead keeps its
  size.
- "lead parameters": the defaults from the tool, the keys on each operation (none on roughing,
  facing, flat areas or pockets), hidden in control, read as set.

`tests/unit/strategies/SurfaceTest.cpp` (tag `[leads]`), each with a shared check: every lead move
at the lead feed and on or above the real tool's drop-cutter surface (within 0.1 µm); each lead-in
entered from straight above (a rapid or a plunge at the plunge feed), only descending, on to a
cut; each lead-out off a cut, only rising, followed by a rapid up:

- "waterline leads on to and off each loop": on a spherical cap, one lead-in and one lead-out per
  level, each vertical arc 3 mm (½ D), each horizontal lead-in arc 3 mm and tangent to the loop;
  0 turns them all off (plunges to each level); each size as set.
- "contour, parallel, pencil and steep and shallow finishing lead on and off": the same check on
  each, and 0 turns them off.
- "a 3D lead that does not fit is left out, with a warning": parallel passes starting at the
  bottom of a 45° valley, where coming down from behind cuts into the other flank at any size.
  The lead-ins are removed with the warning, each pass is entered straight down at the plunge
  feed, and the lead-outs, tilted on to the flank's plane, fit.

Existing tests that count moves or compare a golden file set the new leads to 0 where they
test something else (the golden contour, the tabs, the containment ratios, the stair-stepped
boss). The contour finishing no-gouge check allows the leads 0.1 µm between their samples.

## Known limitations

- A lead that does not fit is halved, then removed; it is not turned to another direction
  (except the lead-out of a pass with no air side, which tries both sides).
- Height-field test meshes with stair-stepped rims make loops with tiny concave steps, which a
  tangent lead cuts into, so its leads are removed there. Meshes tessellated from smooth or
  faceted CAD surfaces do not have those steps.
- Roughing, facing, flat area finishing and pocketing: a later change.
