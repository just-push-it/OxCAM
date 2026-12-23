# DL-0142: Contour leads with G41/G42

- **Status:** implemented
- **Module:** libs/strategies (`contour`, `openContour`, `Leads`), libs/toolpath (`Compensation`,
  `Smoothing`), libs/post (`lower`, the MASSO post), libs/document (project format)
- **Patent gate:** low (citation only). Turning cutter compensation on along a straight move and off
  along another is what controls' manuals ask for.
- **Author(s):** OxCAM contributors

## Problem

A 2D contour with Wear, Inverse wear or In control (DL-0008, DL-0137) had no vertical lead arcs, and
its G40 went with the retract, on a block that only moves in Z. Controls take that differently. A Haas
lifts straight up and takes the offset off with the next X or Y move. A Fanuc 0i-D with type C start-up
and cancel shifts sideways by the offset in that block. With Lead radius 0 the wear choices also lost
their lead line, so the compensation came on along the wall.

## Approach

The order, with a lead line:

1. down the vertical lead-in arc, without compensation (G18 or G19 where the arc lies in that plane)
2. along the lead line: G17, G41 or G42
3. the lead arc, the contour, the lead arc
4. along the lead-out line: G40
5. up the vertical lead-out arc

- **Vertical arcs** have In computer's sizes and default, half the tool's diameter. Beyond the lead
  line In control's offset is off, so there the arcs are checked with the tool's own centre area;
  the lines and lead arcs are checked as before.
- **Without a lead line** (Lead line length 0, or a lead left out because it would gouge) there is no
  straight move between a vertical arc and the cut, so the vertical arcs are left out, with a
  warning, and G40 goes with the retract as it did.
- **Lead radius 0** with Wear or Inverse wear keeps the line, square on to the cut and off it. In
  computer has no line there, as before. What the tool's centre keeps out of is an offset by the tool's radius `r`,
  nowhere sharper than that, so a stretch `c` of the line enters it by at most `c² / 8r`. Points
  `sqrt(8 r tol)` apart therefore miss nothing deeper than the tolerance `tol`.
- **Which moves.** `compensationStarts` and `compensationEnds` say it once for the post and the
  simulation. It starts on a straight move in the plane that is neither a lead-out nor a sloping lead-in
  (a chord of the vertical arc). It ends on a straight, level lead-out. A lathe's nose compensation
  keeps its own rule.
- **Arc smoothing** (DL-0032) leaves the lead lines of a compensated contour alone, so none is run
  together with the vertical arc beside it. With smoothing off, the lead-out arc's chords carry
  `ofArc`, so G40 waits for the line.
- **The simulation** takes In control's offset off along the lead-out line (DL-0136).
  Rest machining and later setups start from that stock, so their paths can change.
- **Posts.** `compensation_off` comes before the lead-out line in the NC program. The Haas, Fanuc and
  Centroid posts put a pending G40 on the next block, so they did not change. MASSO's looked for the
  code after the line, and now takes it before it.
- **Saved projects.** Format 9 sets both vertical radii to 0 on a contour saved with one of the three
  choices, so it keeps its path. A radius it held was hidden and not used. G40 moves to the lead-out
  line in saved projects too.

In control still uses a lead arc of at least 1.1 times the tool's radius.

## Sources

- Haas, *Mill Operator's Manual* (96-8000), cutter compensation: a G40 block without X or Y takes
  effect with the next move that has one.
- Haas, *Mill Programming Workbook* (2005): G40 on an X or Y move, off the part.
- Fanuc, *Series 0i-D Operator's Manual* (B-64304EN-2), cutter compensation: start-up and cancel types
  A, B and C (parameter 5003); G41 and G42 with G00 or G01 only; the plane chosen before them.
- MASSO G3 documentation, G41: a linear lead-in and lead-out, and X and Y on the first move after G40.

## Correctness and tests

- **`StrategiesTest`** (`[leads]`): the vertical arcs beyond the line for the three choices, closed and
  open; none without a line; In control's shrunk where the tool itself would reach the far wall; the
  line with Lead radius 0, and a pin between its quarters that takes it out.
- **`CompensationTest`:** on after the vertical arc, off along the lead-out line, not on a lead-out arc's
  chords; smoothing keeps the lines.
- **`ControlCompensationTest`:** the four mill posts have G41, G42 and G40 on an X/Y line in G17,
  with smoothing on and off; the three choices simulate without a gouge and leave In computer's
  stock.
- **`ProjectTest`:** a version 5 project's contours open with the leads they were cut with.

## Known limitations

- **Lead lines beyond an arc** are still checked at four points, as in the computer: a long one can cross
  a narrow island between them.
- **In control beside another wall.** The lead line is checked as the wall's program, without the
  tool's radius beside it. On the way in the tool's centre starts on the programmed point, and on the
  way out it now ends there, so within a radius of that point the tool can reach an island or an
  opposite wall. The way in did so before; the way out was a radius to the side, towards the cut's
  end. The simulation shows the gouge; generation gives no warning.
