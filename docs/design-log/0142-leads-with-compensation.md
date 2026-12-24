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
  the lines and lead arcs are checked as before. With G41/G42 a vertical arc is checked every
  `sqrt(8 r tol)`, so that a large one cannot pass over a thin island. In computer checks it as
  closely, against the part without the stock a pass leaves on it (#545).
- **A lead made smaller** than set, because it would gouge the part, is said so once per operation, with
  every Compensation choice. Chamfers share the code and still do it silently.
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
  choices, so it gets no vertical arcs. A radius it held was hidden and not used. G40 moves to the
  lead-out line in saved projects too, and Wear and Inverse wear with Lead radius 0 gain the line.

- **G40 where the line has no room.** Along the lead-out line In control's tool goes from its radius
  behind the line's start to the line's end. That sweep is checked with the tool's own centre area
  every `sqrt(8 r tol)`. Where it would cut the part (an island, another wall), the line keeps the
  compensation (`ofArc`), G40 goes with the retract as it did, and there is no vertical arc, with one
  warning. A MASSO turns the compensation off along a line only, so its post refuses the contour.
- **The whole tool along In control's lead lines** (#545). The tool's centre starts on the programmed
  line and ends its radius beside the line's end. That sweep is checked every `sqrt(8 r tol)` against
  where the centre cuts the part itself: the shape offset by the tool's radius, whatever stock a pass
  leaves. The lead-out line is clear when G40 can come off along it, or when the tool clears the part
  beside it with the compensation on. Each line that is not clear is halved until it is, down to 1.1
  times the tool's radius (a MASSO refuses a line of the radius itself), with a warning that gives its
  length. A line set shorter than that is used as set or refused. When the shortest one cuts the part,
  generation refuses. The lead arc keeps the size it has with the whole line. Where the programmed line
  itself had no room, the leads were left out and the tool went down on the wall. Now they are fitted
  with shorter lines, or refused, unless the cut is clear without them (an open contour's extension).
- **Chamfers** share the code and keep their own checks (`ContourParams::checkWholeLeads`).
- **In control's Lead radius.** The tool follows the inside of the lead arc, so the arc has to be
  larger than the tool's radius. The path always had at least 1.1 times it, whatever the field said.
  That is now the default (`ParamDef::toolDefaultWith`, which sees the other parameters). Any radius
  larger than the tool's is used as set, and one that is not is refused. Before format 9, one below
  1.1 times the tool's radius opens as the radius that was cut. A formula stays as written.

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
- **`StrategiesTest`**, also: a rib and a slot's far wall beside the lead-out line keep G40 on the retract,
  and the simulated tool clears them; In control's default and refused lead radius; a thin pin the
  tool hits only on the way along the line. A 60 mm vertical lead stays clear of a 0.2 mm pin anywhere
  under it, in In computer too. Slots of several widths, whole and in stretches, and an open contour:
  lines as set, halved, at their shortest and refused, with the simulated tool's distance to the walls.
- **`ProjectTest`:** a version 5 project's contours open with the leads they were cut with, In control's
  lead radius included.

## Known limitations

- **Lead lines beyond an arc** are still checked at four points, as in the computer: a long one can cross
  a narrow island between them.
- **In control's lead arc** is checked as the wall's program, without the tool's radius beside it. Its
  ends are clear, so only a large one could cut something small between them.
- **In control without a lead line** still cuts the wall where the compensation comes on along it.
- **Formulas that read `#lead_radius`** of an In control contour that has none set get the new default.
- **A saved formula for In control's lead radius** cuts as written now: refused at the tool's radius or
  less, and a smaller arc than before between that and 1.1 times it.
