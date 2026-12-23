# DL-0137: Wear compensation on 2D contours

- **Status:** implemented
- **Module:** libs/strategies (`contour`, `openContour`), libs/toolpath (`Toolpath::wearOnly`),
  libs/post (`lower`, the MASSO post)
- **Patent gate:** low (citation only). G41/G42 with a wear value in the offset register is standard
  shop practice.
- **Author(s):** OxCAM contributors

## Problem

A contour offered compensation in the computer (no adjustment at the machine) or in the control (the
program is the wall, and D holds the tool). Many shops want the tool's centre in the program and only
its wear in D.

## Approach

**Compensation** has four choices:

| Choice | Path | G41/G42 (climb / conventional) | D |
|---|---|---|---|
| In computer | tool centre | none | not used |
| Wear | tool centre | G41 / G42 | wear |
| Inverse wear | tool centre | G42 / G41 | wear, opposite sign |
| In control | the wall | G41 / G42 | the tool |

- **The path** of the wear choices is In computer's: the same offset, passes, levels, tabs and lead
  arcs, checked against the same tool centre area.
- **Vertical leads** are left out, as with In control: G41/G42 starts and ends on a straight move in
  the plane.
- **The lead line** is the user's (Lead line length). Without one the compensation cannot start before
  the wall, and `lower` warns as it does for In control. With **Lead radius** 0, In computer leaves out
  the line with the arc; the wear choices keep it, straight on to the wall and off it, where it
  clears the part, since G41/G42 has to start off the wall.
- **`Toolpath::wearOnly`** says that a compensated path is the tool's centre. The collision checks
  then add no radius, the simulation runs the path as it is (a wear of zero, DL-0136), and the post
  gets `wear_only` on `compensation_on`.
- **Posts.** Haas, Fanuc and Centroid write G41/G42 with D and G40 for either kind. MASSO has no D and
  offsets by its tool table's diameter, which in these modes holds only the wear, so its post does not
  ask for lead lines longer than the cutter's radius; it still needs a line on and a line off.

## Sources

- P. Smid, *CNC Programming Handbook*, Industrial Press: cutter radius offset from the tool's centre
  path, and wear offsets.

## Correctness and tests

- **`StrategiesTest` "contour: wear compensation":** closed and open, inside and outside, climb and
  conventional: the same moves as In computer without vertical leads, and the side; with no lead arc,
  a lead line square to the wall at both ends.
- **`ControlCompensationTest`:** the posts for Haas, Fanuc, Centroid and MASSO; the wear choices
  simulate as In computer; collision clearances have no radius added.
- **`MassoPostTest`:** a short lead line is taken with wear only, an arc is still refused.

## Known limitations

- **Vertical leads** could be kept outside the compensated stretch (down, G41 along the line, the
  cut, G40 along the line, up). That needs `lower` to choose the moves that carry G41 and G40.
