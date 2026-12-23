# DL-0134: Simulating the control's cutter compensation

- **Status:** implemented
- **Module:** libs/toolpath (`compensatedByControl`), libs/document (`millCutPath`,
  `simulateSetup`, `stockBeforeOperation`)
- **Patent gate:** low (citation only). Offsetting a path by the cutter's radius is what every
  control does under G41/G42; the behaviour is from controller documentation.
- **Author(s):** OxCAM contributors

## Problem

A 2D contour with compensation in the control (DL-0008) has the wall itself as its program. The
simulation ran the tool's centre along that program, so every such contour simulated as a gouge as
deep as the tool's radius, whether the program was right or not. Lathe operations do not have this
(DL-0051).

## Approach

`compensatedByControl(path, radius)` gives the path the tool's centre runs on the machine. The radius
is half the tool's entered diameter: the simulation takes it that the offset page holds the tool as
entered in OxCAM. The simulation (playback, stock, collisions, compare), the stock for rest machining
and the stock a later setup starts from all use it (`millCutPath`). The toolpath and the G-code are
untouched.

It works on the program, not by regenerating the operation in the computer as the lathe's does: a
lead that would gouge on the machine has to gouge here too.

- **On.** Compensation starts on the first straight feed move across the tool, where `post::lower`
  writes G41/G42. What comes before it, a lead-in arc without a lead line, runs as programmed, with
  the centre on the wall. The starting move ends square to the next move's start, a radius off.
- **Along the wall.** Lines move sideways by the radius and arcs change their radius by it.
- **Outside corners** are rolled round. Controls differ (some run on to where the offset lines
  cross), but the part comes out the same.
- **Inside corners** stop where the two offset walls, run on past their ends, cross.
- **An arc tighter than the tool** has no offset, and the centre passes to its other side: it gouges.
  A control may stop with an alarm instead.
- **Off.** G40 goes with the retract, which only moves in Z: the tool goes straight up from the offset
  wall and the offset comes off with the next move across.
- **Tilted operations** are compensated in the plane across their tool axis. In the WCS their arcs
  are short lines, but a mill's program still has the arcs: those lines are marked (`Move::ofArc`),
  so compensation does not start part way round a lead-in arc.

## Sources

- P. Smid, *CNC Programming Handbook*, Industrial Press: cutter radius offset, start-up, corners and
  cancellation.
- Fanuc-style operator's manuals, "Cutter compensation": start-up square to the next block, and a
  cancel in a block without movement in the plane taking effect with the next one that has it.

## Correctness and tests

- **`CompensationTest`:** G41 and G42 round a square keep exactly the radius from it; inside corners;
  tangent fillets, a line into an arc, full circles; an arc tighter than the tool gouges; a lead-in arc
  without a line runs as programmed; tilted planes; fixture hits stay on their moves.
- **`ControlCompensationTest`:** climb and conventional, the block fixture's pocket wall and outside
  simulate without a gouge and leave the stock the same contours leave when compensated in the
  computer; without a lead line they gouge at the leads; the stock for rest machining and for the next
  setup is the compensated one.

## Known limitations

- **Look-ahead:** corners look at the next move only. Walls with steps shorter than the tool's radius
  in an inside corner can gouge here where a control that looks further ahead would not, or would stop
  with an alarm.
- **MASSO** writes G40 on the lead-out line instead of the retract, so its tool ends that line up to
  a radius to the side of where the simulation shows it, off the wall either way.
- **The checks at generation** (Avoid / trim, Fail) still run on the program with the radius added to
  their clearance (DL-0114).
