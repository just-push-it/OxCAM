# DL-0020: Turning strategies, insert outlines and nose-radius compensation

- **Status:** implemented (phase 8)
- **Module:** libs/tooling (`turningShape`), libs/strategies (`Turning.hpp`), libs/cad
  (`axialProfile`), libs/document (`latheGeometry`, `turn_*` operations)
- **Patent gate:** low (citation only). These are the classic lathe cycles: facing, axial
  roughing with a profile pass, contour finishing, plunge grooving, multi-pass threading and
  parting off.
- **Author(s):** OxCAM contributors

## Coordinates

A lathe setup's WCS Z axis is the spindle axis, with the part's front at its largest Z.
Strategies work in the lathe plane (u = Z, v = radius). Toolpaths use the common IR with
x = radius, y = 0 and z = axial position, so statistics, JSON, solve and post apply unchanged.

The part's half profile is `cad::axialProfile`: the model is sectioned by the WCS XZ plane and
the half with x ≥ 0 is kept. It is done by turning the shape so that plane becomes Z = 0 and
reusing the planar section.

The stock is a bar:

- **Cylinder stock:** on the WCS Z axis, used as it is.
- **Other stock kinds:** the part's envelope grown by the side, top (front) and bottom (back)
  offsets.

## Insert outlines

`tooling::turningShape` gives a closed convex outline relative to the programmed point:

- **Turning inserts (ISO shapes C, D, K, S, T, V, W):** a rhombus with the insert's included
  angle α, as on a 93–95° holder.
  - The trailing (end) edge leaves the nose at max(5°, 85° − α) above +Z, and the leading edge
    follows at α.
  - The nose is rounded to r_n. The programmed point is the imaginary tip, so the nose centre is
    at (r_n, r_n).
  - Round inserts (R) are circles.
  - Inside (ID) tools are mirrored in the radius.
  - *Amended 2026-11-01.* The outline is the shape's own, not always a rhombus. It walks from the
    nose along the shape's sides around the inscribed circle: triangles (T) and the regular
    pentagon, hexagon and octagon (P, H, O) with side ic · tan(π/n), trigons (W) with six equal
    sides of (ic/2)(tan 50° + tan 10°), rhombi with side ic / sin α. Rectangles and parallelograms
    (L, A, B, K) stay rhombi on the circle, as their length is not in the tool. The nose and both
    cutting edges, all the toolpaths use, are as before; the simulation sweeps the true shape.
- **Grooving and parting inserts:** the insert width with rounded bottom corners. The programmed
  point is the left (−Z) bottom corner.
- **Threading inserts:** a 60° form with the programmed point at the tip.

## Nose-radius compensation (in the computer)

A round nose must stay outside the part grown by the allowance a, so its centre stays outside
C = part ⊕ (a + r_n), computed with a polygon offset.

Programming the imaginary tip (centre − (r_n, r_n) for OD tools) makes straight axial and radial
cuts land exactly on their targets. Tapers and radii are compensated by the offset. G41/G42
compensation in the control is not used for turning.

**Contour path.** The finish and profile passes follow the outer envelope g(z) of C from the
front to the back.

- g is piecewise linear between C's vertex Z values, with jumps at walls. It is evaluated just
  in front of and behind each breakpoint.
- The path is limited so it never descends towards −Z faster than the insert's trailing edge
  allows: path(z) = max(g(z), previous − tan(trailing angle) · Δz), with exact crossing points.
- Rising faces (shoulders) are climbed by the leading edge (95° lead).
- Inside paths use the bore's inner envelope, mirrored.

## Strategies

| Operation | What it does |
|---|---|
| **Face** | Evenly spaced axial levels from the stock front to the part front (+ allowance). Each feeds radially past the axis by the overshoot **plus r_n**: the nose centre must cross the axis, or its arc leaves a nub (0.06 mm with r_n 0.8 and 0.5 overshoot). Tubes stop short of the bore. |
| **Rough (OD/ID)** | Evenly spaced radial levels down to the allowance (see below). Ends with a **profile pass** along the allowance, which removes the steps the level passes leave (at most one depth of cut), so finishing meets a uniform allowance. Inside roughing needs a bore in the stock. |
| **Finish (OD/ID)** | The contour path with zero (or the given) allowance, with a lead-in from the front and a radial lead-out. |
| **Groove** | Recesses are where the part lies more than 0.01 mm below its profile seen from the front (the running maximum, i.e. the contour path with zero descent). Each is plunged from its back wall forward, at most the plunge step apart (80% of the insert width unless set); each plunge goes down to the highest floor under the insert. Pecking is optional. Grooves narrower than the insert are reported. |
| **Thread** | ISO depth 0.6134 P by default, degressive radial infeed (depth · √(k/n)), spring passes, a run-up of 3 P in air, and constant rpm. Each pass is a spindle-synchronized `Move::pitch` move (posted as G32). |
| **Part off** | The insert's right face cuts the part's back face. It plunges past the axis, with the preset's part-off end feed over the last `slow_distance` (DL-0054) and optional pecks. |

**Finish's spring pass (#607, amended 2026-12-26).** Off by default. It appends the finish's own moves
once more, so points, feeds, leads and G41/G42 are the first pass's; it is not worked out from the
stock left, which a second Finish operation is, and which can end that one at an inside corner.

- *Between the passes* the tool takes the finish's own way out, then goes straight back to where the
  finish begins. It goes by the start point only where the insert would meet stock on that line that the
  first pass has left: the stock less all that the insert went through (`sweptBy`), In control where
  `noseByControl` takes it.
- *Several passes,* between an Outer and an Inner limit, are run as a set twice: each stretch then has
  the passes beside it finished before it is cut again.
- *Simulating In control:* `latheCutPath` works out the single pass and repeats it. Its corrections at the
  start and the end are for one pass.

**Roughing levels in detail.** Each level's pass runs from the front towards −Z until the nose
reaches C. A level exactly on the allowance is kept by testing 1e-5 mm off the boundary: the outlines
are exact to about 5e-7 mm, and with less the last pass stopped where it started on many diameters
(#622). Material in
front of the part's front face is left to facing. Levels with no material between them and the
previous level are skipped.

**Against the stock that is there (#385, #393, #394).** Which stock an operation starts from is its
Stock setting (DL-0133): the setup's with the earlier holes, or what the earlier operations left
(`turnWorksOnStockLeft`).

- *Exits.* An outside pass that ends at programmed point e looks at the stock behind it, over the
  insert's reach behind its programmed point up to e (`stockBehind`). Where that stock stands
  above e (the bar left for the part-off, or the stub in front of the chuck), the lead-out feeds
  radially up its face to its radius plus the clearance, and the rapid starts there. Radially is
  the only way that is clear of both sides: the profile in front descends no steeper than the
  trailing edge, so moving up only opens the gap, and moving towards +Z could meet a collar.
  Finish and roughing's profile pass do this. A finished bore leaves along Z at the smallest of
  the lead-out's radius and the narrowest bore (part and stock) between the end and the front,
  less the clearance.
- *Out of a bore with bar behind the part (#629).* A bore's pass that ends behind the part's back end
  leaves a step of bar there, around a narrower drilled hole. The lead-out used to back off by the
  clearance and rapid in across that step, whose face a leading edge at 95° leaves sloped, so the
  rapid faced it. Now the lead-out feeds on in at the same Z (`clearOfBarBehind`), as it does outside,
  until the whole insert is the clearance off the hole. Where the insert is inside the hole already
  after backing off, or no bar is left, the program is as before. In control the lead-out goes a nose
  radius further, because the control still holds the nose that far off its end. A hole drilled no
  further than the pass sends the tool to the axis through the bar, and the simulation reports what
  that meets.
- *Out of a bore after roughing (#642).* The clearance radius is measured at the narrowest bore the tool
  passes, not at the depth where the profile pass ends, which in a drill point or a smaller step is
  narrower still. Roughing used to rapid out to the clearance radius there. Where its last pass ends
  closer to the axis than that, it now goes out along Z at the radius it has, and to the clearance
  radius in front. With an inner or outer limit it left that way already (`followRun`).
- *Trimming to the stock.* `trimmedToStock` keeps the last segment that comes within the nose of
  stock to cut, and now cuts that segment where it leaves that reach (bisection along it), so a
  pass does not run down a hole drilled past the bore it finishes.
- *A blind bore's bottom (#633).* That trim takes 0.05 mm or less for nothing to cut, so a finish stopped
  at the bottom's corner, and the rapid in to the axis went through what was left. Where a bore ends in a
  flat bottom and the trimmed pass got to it, or into the round or chamfer up to it, the finish now goes on
  to the axis (`toBottomCenter`), with nothing left there too. That includes a steep chamfer or a taper
  already to size, which the trim ends partway: the rest is followed when it leans toward the axis by more
  than about 1.1° per side. A pass that ends on a straight wall, above a deeper step or a drill point, ends
  where it did, and so does one with an inner limit or a Z back.
- *What roughing cannot reach.* The region a nose can sweep is the open side of the profile
  pass's nose-centre path (with the trailing and leading edge limits), grown by the nose radius
  (`noseReach`). Roughing's material less that region is what it leaves. Each piece that holds a
  disc wider than the depth of cut is reported, with its Z range and the widest such disc
  (bisection on inward offsets). Nose fillets and a 95° holder's leading-edge wedge on an
  ordinary shoulder stay below that.
  The piece is measured only where it is that thick (#483, `thickPlaces`): what is left is
  shrunk by half the depth of cut and grown back by the same, a morphological opening, which
  drops every part no disc that wide fits in. A thin skin along the part, joined to a thick
  place behind a collar, used to stretch the reported Z range over its whole length.
- *Finishing that roughs: removed (#498).* Finishing used to warn where its pass swept stock
  holding a disc wider than 1 mm ("rough it first"). The maintainer decided finishing should not
  have this warning; it is gone, not reworded. Roughing still says where it leaves stock thicker
  than its depth of cut.
- *Grooving,* with Remaining stock (DL-0133). Each plunge starts at the clearance above the highest stock under the insert's
  width; the tool moves between a groove's plunges at the clearance above the highest stock
  over the groove, and between grooves at the bar's radius as before.

**Feeds.** Turning feeds come only from the insert's cutting preset: its surface speed, and its
feed per tooth read as feed per revolution. There are no built-in defaults. An operation without a
preset, or whose preset lacks the speed or (except for threading, which feeds by the pitch) the
feed, fails to generate with a message naming the tool. New tools get a starting preset,
"Default (check before use)", that the user checks against the insert vendor's data.

- with constant surface speed (G96 with a G50 limit, on by default): spindle =
  min(vc / (π · d_stock), limit) to start, the rpm rising towards the axis up to the limit;
- at a constant rpm (G97: constant surface speed off, and always for threads): spindle = the
  operation's Spindle speed, exactly as set. The cutting speed and the limit are not used, and
  the editor does not show them. A Spindle speed of 0 refuses to generate, naming it (ADR-0004).
  Next to it the editor shows the cutting speed it gives, π · D · rpm, at the thread's major
  diameter (threading) or the stock's diameter (the others) (#291).
  Typing a cutting speed sets the Spindle speed to round(vc / (π · D)); nothing else is stored;
- cut feed = f · spindle.

Earlier versions turned a constant rpm at min(vc / (π · d_stock), limit). A project from one opens
with each such operation's Spindle speed set to that value, rounded to a whole rpm, and says so;
an operation without what that needs keeps 0 and is refused until it is set. Projects saved now
always carry the field, so only those files are filled in.

## Sources

- P. Smid, *CNC Programming Handbook*, 3rd ed., Industrial Press, 2008. Covers lathe cycles,
  imaginary tool tip programming, nose-radius compensation, threading infeed and G32.
- ISO 1832:2017, *Indexable inserts for cutting tools — Designation*. Shape letters and included
  angles (paraphrased).
- ISO 68-1:1998 (basic profile of metric threads) and ISO 965-1. External thread depth.

## Correctness and tests

- **`TurningStockTest` "a finish's spring pass repeats its moves":** outside, in a bore and in a blind one,
  both directions, both compensations, with and without limits: the second pass's feed moves equal the
  first's, and the way back meets no stock. Two more have a disc of stock in front of the part, which
  the tool goes round, and a bore whose front was not faced, where it goes straight back. `LatheStockTest` "nose compensation in the control" has the
  posted and the simulated passes.
- **`TurningStockTest` "a finish feeds along a blind bore's bottom":** 0, 0.02, 0.05 and 0.1 mm left, two
  noses, a sharp and a round corner, both directions and compensations, and an inner limit. Another has a
  step and a drill point below a shoulder, and a third a steep corner and a straight wall, both to size.
- **Insert outlines (`tests/unit/tooling`):** the nose touches the tip box, the outline is
  counter-clockwise, ID tools are mirrored, and the groove width is right.
- **Axial profile (`tests/unit/cad`):** the shaft's half profile has the right area and bounds.
- **Simulation (`tests/unit/sim/LatheTest.cpp`):**
  - Face, rough and finish of a stepped shaft: no gouge. Only the shoulder fillet r_n²(1 − π/4)
    and the bar behind the part remain.
  - A 20° taper finished with a D insert: no gouge, nothing left on the taper.
  - Grooving clears a recess to within the insert's corner radii.
  - Threading: degressive depths and spring passes.
  - Parting off separates the part.
- **Document (`tests/unit/document`):** the shaft fixture on the generic lathe (face, rough,
  finish, part off):
  - no gouge;
  - the remnant behind the part-off cut is the only excess;
  - playback works;
  - the lathe post back-plot verifies.

## Known limitations

- **Arcs:** turning toolpaths contain straight moves only (compensated arcs are sampled at the
  chordal tolerance). G2/G3 in the XZ plane is not used yet.
- **Undercuts and back faces:** these are not roughed (Type I roughing). Grooving handles
  rectangular and sloped recesses.
- **Raw stock:** roughing assumes the raw bar, not the in-process stock. Passes over a faced front
  cut air. In-process turning stock would fall under IP-0002.
- **Threads:** no flank or alternating infeed, multi-start threads, internal threads or tapered
  threads yet.
- **Holder collisions:** the insert holder is not checked against the part.
