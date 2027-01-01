# DL-0051: Nose-radius compensation in the control

- **Status:** implemented
- **Module:** libs/strategies (`turnFinish`), libs/document (`latheCutPath`, `generateToolpath`,
  `simulateSetup`), libs/post (`FanucLathe`)
- **Patent gate:** low (citation only). G41/G42 are the controls' own; syntax from controller
  documentation.
- **Author(s):** OxCAM contributors

## Problem

Nose-radius compensation happened only in the computer: the program held the offset path, so an
operator could not correct a worn insert or a different nose radius with a wear offset the usual way.
The tool's tip orientation reached the post and went nowhere.

## Approach

**Nose compensation** on `turn_finish`: In computer (as it was), or In control (G41/G42).

**The program.** In control, the passes lie on the profile itself (plus the stock to leave), at the
programmed sharp tip, as the control expects. Coming on takes a move across the radius, so the lead-in
gets one. Rapids turn it off (`Lower`, as in milling).

**The start at a limited Z (#577).** G41/G42 comes on along the lead-in and ends square to the next
move, so the nose's centre is square to the point the program starts from. Started at the Z front
itself, the nose reaches a radius past it: into a shoulder closer than that, and too deep at its foot.
Where the user sets the Z the pass starts from (Z front, or Z back when the tool runs away from the
chuck), the program starts where that puts the nose's centre a nose radius in front of it, as in the
computer (`controlStart`). The stretch of profile at that Z is drawn out straight to the front, on past
an edge just in front of it (a shoulder's, or the part's front end). Where the nose would then cut the
part, as from the inside of a fillet, or where that stretch is the shoulder itself, the program starts
on the profile in front of it instead. The rapids and the checks of what
stands in front stay as they were, and one feed move goes from them to the start: with two,
compensation would come on at the first and hold the nose off the second. A start that a diameter limit
makes, and one over the whole part, stay on the profile where they begin.

**Which side.** Passing along the chuck-ward direction, outside is G42 and inside G41. Mirrored for back
turning (DL-0050) they swap, since the material then lies on the other side of the direction of travel.

**ADR-0004.** No feed changes: the program's feeds are the preset's. The control's offset changes where
the tool runs, which is what the user set on the machine.

**Tip orientation.** The control offsets by the tool's tip orientation, so it matters now: a tool whose
orientation does not suit the cut (3 outside, 2 inside, 4 and 1 mirrored) is refused, naming both
values. The generic lathe post writes what the offset page must hold as a comment before coming on.
There is no G-code word for it on a Fanuc-style control: it sits on the geometry page.

**Simulation (`latheCutPath`).** What the machine does with a compensated program is the path computed
in the computer, so that is what the simulation cuts: the operation regenerated with compensation in
the computer. The program posts the profile, the simulation shows the nose's true path, and earlier
stock for a later operation uses the same (`latheStockBefore`). The checks at generation run against
the programmed path, within a nose radius of the real one.

**The two ends of the pass (#449).** `noseByControl` reads the program as the control does. Where the
user set the Z the pass starts from, the simulation takes the start from the program: it can come on to
an edge differently from the path in the computer. On a slope, or just behind an edge, the computer's
start lies below the surface and is refused as if stock were in the way; the simulation then runs the
program's path alone. A lathe's compensation stays on through the lead-out, up to the rapid. The lead-out
goes straight off the part, an inside corner, so the nose's centre stops a radius short of the Z the pass
is programmed to. At a Z the user set it does so in the computer too. To the back end the computer runs
the centre the whole way, so there the simulation stops it a radius short (`endedAs`, #576): with Past
back end under the nose radius, a ramp of the nose's shape stays at the part's end, and later operations
find it in the remaining stock. With more, what stays is in the bar behind the part. The program is the
same either way.

A pass that ends at a diameter limit has the same ramp where the limit is the diameter of a cylinder the
part drops away from, or on a taper falling by under about 0.7° (0.8 mm nose; 1.4° with 0.4 mm). Not shown
yet: the ramp at a limit just below the cylinder (0.05 mm on the radius) and on a steeper falling taper
(3°). The control leaves it there too, and the simulation shows those ends finished.

**Where the nose does not fit (#585).** A fillet tighter than the nose, a narrow groove or a shallow dip:
the control offset a profile the nose could not follow, up to 1.25 mm into the part by the geometry.
`withinReach` finds those places from the nose's centre path, where the nose touches the part twice, and
joins the two touching points with a round 5% larger than the nose, in moves of up to 0.2 rad. Everywhere
else the program is point for point the profile, sharp inside corners included.

- *A round, not a corner:* drawing the two stretches out to where they meet gives the exact path of the
  nose, but puts the programmed point up to 3 mm inside the part. With a smaller nose radius on the offset
  page, or none, the tool would go there. The round stays outside the part.
- *5% larger:* with the nose's own radius the moves have no length once they are offset, which a control
  can take for interference. It leaves a little more than the path in the computer: 2% of the nose radius
  in a square corner with a fillet too tight for the nose (0.02 mm with 0.8 mm), 10% where a 35° insert's
  way down meets a groove's wall (0.08 mm), and up to 15% in a groove just narrower than the nose
  (0.12 mm). The simulation runs the computer's path there, and does not show it.
- *Where it fits:* every programmed move keeps some length once it is offset. A jog of 2 um in a
  shoulder (the adapter demo's flange has one) fails that: its move is offset a nose radius into the
  wall. Its inside point, up to 5 um, is left out. An ordinary corner, with both sides longer than the
  nose radius takes off them, keeps its program exactly.
- *A short piece of the nose's path (#606):* at some wall heights the path meets its way round the
  wall's top a few microns before the next point of that. The piece between says nothing about the
  direction, and joined to the next one it put the corner up to 0.02 mm off, so no touching point was
  found and the corner stayed sharp. Where that happens, and only there, the direction is taken from
  the first point over 0.02 mm away. Taken from there everywhere, it put corners between the few-micron
  steps of a bore that a cross hole meets, and the nose went back and forth along them.
- *Nearly fits:* a move may come out at most 0.005 mm short once it is offset. It was 1% of its length,
  0.02 mm on a 2 mm wall.
- *Stock to leave:* the program is the part's profile moved by its two values, and what the nose reaches
  is worked out from that one. The path in the computer is one nose radius off the same profile, so the
  two and the simulation agree ([DL-0149](0149-turning-stock-to-leave.md)).
- *What controls do in a corner tighter than the nose* is in no Fanuc or Haas manual we could read: the
  Fanuc 0i-TC alarm list has 041 for overcutting, without saying which shapes give it. The program does
  not depend on it.

**Down a drill point (#611).** A blind bore's pass ends with the nose's centre on the axis. In a cone the
nose is against both sides of it there, `rn / cos t` in front of the point, for sides at `t` to the face.

- *In the computer, and roughing's pass along the profile:* the path ends where it crosses the axis
  (`noseCentrePath`). It kept the Z of its next point, which lies past the axis, so the last move tilted
  into the cone: 0.21 mm with a 0.8 mm nose and a 118° point.
- *In the control* the program ran on to the point, and the nose past the axis into the other side.
  `withinReach` now ends it on a flat, square to the axis, that touches the nose there. As in the other
  corners the nose is taken 5% larger, so the move along the flat keeps some length. The corner of
  the flat lies on the cone, not inside the part. Where the bottom is curved, the program follows the
  nose's tangents instead, with as few corners as stay out of the part. All of it is worked out from
  the wall where the nose touches it: the nose's path can end in a piece of a few microns, which does
  not say which way the wall goes.
- *A flat at least `rn tan(t/2)` in radius* has room for the nose: nothing changes.

**A first stretch too short for the nose (#625).** Some models have 0.005 to 0.02 mm of straight diameter
between the front edge and a taper, a chamfer or a round. The nose does not fit the corner behind it. Its
path does not touch the short stretch, so no round was found to join there, and the control pushed the nose
into the taper: 0.02 mm at 20° with a 0.4 mm nose, up to 1.9 mm at 75° with a 1.2 mm one.

- *When:* a first stretch no longer than the nose radius, and an inside corner within two radii of the edge
  that takes more off its moves than they have. Every other program is kept point for point.
- *What:* `withinReach` puts the nose (5% larger, as above) against the front edge and the first point or
  stretch behind it where it clears the whole profile. The program goes round the nose from the edge to
  where it touches, in moves of at most 0.15 radians, and follows the profile from there.
- A little stays in front of the taper where the nose does not reach, as in the computer.

**A lead-out the nose does not fit in front of (#586).** With the compensation on along it, a lead-out
shorter than the nose radius (a 1 mm one with a 1.6 mm nose) ends with the nose 0.6 mm in the part, and a
last move shorter than the nose (a limit just below a step) runs it into the step. The length is the
user's, so `shortEnd` keeps it and takes the compensation off along the lead-out: `G40` on that move
(`Move::endsCompensation`), not on the rapid after it.

- *Where the pass ends:* where the nose's centre stops with a longer lead-out, one radius short of the
  end's Z, or on the way down to a limit where the tip is on the limit, as in the computer. On the end of
  the programmed profile that is square to the nose. Where that is an edge the nose is rolling round, a
  move of a tenth of the radius sets its direction. A pass that goes past the part's back end but stops
  there with the stock runs on until the nose has finished the end, never past the *Past back end* set.
  That is the very place where one stretch ends and the nose starts round the next point, so the search
  takes a rounding's worth more there (#636): it could miss both, and the lead-out then kept a compensation
  it had no room for.
- *The lead-out* then runs from that tip straight out to where it ended before, so the program's Z moves
  by a nose radius on the `G40` move while the nose's does not.
- *A wall too low for the nose* at a limit: the pass ends at its foot and the lead-out goes up it.
- *Sources:* the Haas ST/TL lathe programming workbook has the nose compensated at the start of the `G40`
  move and uncompensated at its end (p. 62), and a last compensated X move of less than twice the nose
  radius on the diameter overcutting (p. 68 and 72). We could not read Fanuc's chapter on it.
- *Not covered:* a pass shorter than the nose radius keeps its program, except along the bottom of a blind
  bore, where `G40` is on the lead-out too: with 1.6 mm and a 0.5 mm lead-out the nose went 1.1 mm into the
  bottom, by calculation, and now stays off it.

Every other finish keeps `G40` on the rapid. The generic Fanuc, Haas and Centroid lathe posts write it on
whichever move it comes with; the MASSO lathe post refuses compensation in the control.

Rough and profile passes stay in the computer: nothing is gained from wear offsets on them.

## Correctness and tests

- **`LatheTest`:** in the control the taper's program lies on the taper; G41/G42 by side and direction.
- **`LatheStockTest` "starts a nose radius in front of its Z":** the nose's path worked out from the
  posted program, at 0, 0.3 mm and a nose radius from a shoulder, outside and in a bore, both ways; at
  the front end, behind an edge, on a taper, a round and a fillet. The nose never comes closer to the
  part than its radius, it cuts the surface at the Z front, and the simulation cuts as posted.
- **`LatheStockTest` "follows only what the nose reaches":** fillets, grooves, a small step and a
  2 um jog, outside and in a bore, both ways: the nose stays off the part, the program never enters it,
  and the simulation cuts as posted. Shoulders the nose fits are programmed as they are.
- **`LatheStockTest` "goes off along a lead-out":** lead-outs under and over the nose radius, a Z before
  the end, on a rise and past a shoulder, limits below, at and above a step, outside and in a bore, both
  ways: one `G40`, the nose straight out by the length set and off the part, simulated as posted.
- **`LatheStockTest` "stays off the bottom of a blind bore":** passes along it shorter and longer than the
  nose radius.
- **`TurningStockTest` "goes round a corner at any wall height":** slopes from -40° to 30° into walls
  every 0.0043 mm, two noses, on size and under it, outside and in a bore, both ways: the nose, offset as
  a control does it, stays within 0.01 mm.
- **`TurningStockTest` "down to a drill point":** both compensations and roughing, points of 90° to 140°,
  without a flat, with one too narrow and one wide enough: the nose stays off both sides of the cone,
  ends on the axis and leaves no more than it must.
- **`TurningStockTest` "down to a curved bore bottom":** rounds and curves of 0.55 to 1.5 times the nose at
  the bottom of a drill point: the program and the nose stay out of the part.
- **`LatheStockTest` "leaves a ramp at the back end":** outside and in a bore, both ways, with Past back
  end at 0, half a nose radius, one and more: the simulation cuts as posted, and the part's end is
  finished only from one nose radius on.
- **`LatheStockTest` "leaves a ramp at a diameter limit":** outside and in a bore, both ways, limited to
  the diameter of a cylinder with a drop behind it: the simulation cuts as posted, ramp included.
- **`LatheStockTest` "nose compensation in the control":** the program lies on the part's radius; the
  lead-in crosses the radius; it posts G42, G40 and the offset page's comment, and verifies against its
  back-plot; the simulation has no gouge; a wrong tip orientation is refused.

## Known limitations

- **Program zero of the wear offset:** the program assumes a wear offset of zero, as any program does.
- **Arcs:** the path stays straight lines, which controls compensate the same way.
