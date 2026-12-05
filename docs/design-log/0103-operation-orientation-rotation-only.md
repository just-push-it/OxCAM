# DL-0103: An operation's orientation is a rotation of the setup's WCS, typed as Tilt, Lean, Spin

- **Status:** implemented
- **Module:** libs/document (`ToolOrientation`, `OrientationAngles`, `operationFrame`, project
  file, `operation.set`), apps/opencam-gui (operation panel, Orientation tab)
- **Patent gate:** low (citation only). Composition of rotations about coordinate axes and its
  inverse (Euler angles).
- **Author(s):** OxCAM contributors

## Problem

An operation's tool orientation (DL-0036) was a frame in the setup's WCS: an origin and axes.
**Z ⟂ face** put the origin at the picked face's centre, so a pick moved the operation's frame
off the setup's WCS origin (on a 4th-axis setup to -4.311 / 0.032 / -1.063 in). Heights from
"WCS zero" and an operation's own work offset moved with it, and the tab showed Origin X/Y/Z
fields nobody asked for. The **Tool axis** list (the setup's WCS, six fixed directions, Custom)
could not show or set any other direction, and gave no way to type one (issue #90).

The orientation should turn the setup's WCS about its origin and never move it. It should be set
by a pick or by typed angles, the angles showing what a pick gave, and cleared by one button.

## Approach

### Data

- `ToolOrientation` holds the operation's X and Z axes in the setup's WCS and the work offset; it
  has no origin. `frame()` is those axes at the WCS origin; `operationFrame(op)` is a pure
  rotation. Everything that worked in the operation's frame (generation, heights, rest stock,
  fixtures, the post's index and positions, the simulation) is unchanged and now always turns
  about the WCS origin.
- The project file keeps `tool_orientation: {frame, work_offset}` with the frame's origin written
  as zero, so earlier versions read it. A file with another origin loads with it dropped: the
  operation's frame becomes the turned WCS. Its toolpaths change where they depended on the
  origin (heights from "WCS zero", an own work offset), so `kToolpathRevision` is bumped.
- An own work offset (`work_offset` ≥ 1) is measured at the setup's WCS origin with the machine
  at the orientation's index (DL-0036 measured it at the frame origin).

### The turns: Tilt, Lean, Spin

An orientation R (columns: the operation's X, Y and Z in the WCS) is written as three turns of
the setup's WCS, in this order:

1. **Tilt** about the WCS X axis,
2. **Lean** about the Y axis as tilted,
3. **Spin** about the new tool axis,

that is R = Rx(tilt) · Ry(lean) · Rz(spin) (intrinsic X-Y'-Z''; read with fixed axes, the same R
is a spin about Z, then a lean about the WCS Y, then a tilt about the WCS X). The tool axis is

    z = (sin lean, -sin tilt · cos lean, cos tilt · cos lean)

Tilt comes first because the common rotary axis on the user's mills is a 4th axis about X: any
tool axis in the WCS's YZ plane is a Tilt alone (Tilt 90 is the front face, the A index), with
Lean 0. Lean then reaches the directions out of that plane, and Spin sets X without an edge.

Read back (`ToolOrientation::angles`):

- Lean = asin(R₀₂), within [-90°, 90°];
- Tilt = atan2(-R₁₂, R₂₂) and Spin = atan2(-R₀₁, R₀₀), within (-180°, 180°];
- with the tool axis along ±WCS X (|R₀₂| = 1) Tilt and Spin turn about the same axis: Tilt
  reads 0 and Spin takes the whole turn, atan2(R₁₀, R₁₁);
- -180° reads as 180°, and turns under 1e-12 rad as 0, so typed values within these ranges read
  back as typed.

### GUI (Orientation tab)

- **Orient from pick:** **Z ⟂ face** turns the tool axis to the face's outward normal, keeping X
  as close to where it was as it can; **X ∥ edge** turns X about the tool axis along an edge
  (again on the same edge reverses it). Neither moves the origin.
- **Tilt**, **Lean**, **Spin** in degrees: they show the current orientation (0 on the setup's
  WCS) and follow picks; typing one sets the orientation from the three, keeping the work offset.
- **Reset orientation** clears it: the operation uses the setup's WCS again.
- The Tool axis list and the Origin X/Y/Z fields are gone. The work offset row and the
  read-only index line ("Indexed to A-90.000°") stay.

### Commands

`operation.set` takes `tool_orientation` as `{x_axis, z_axis, work_offset}` or `{tilt, lean,
spin, work_offset}` in degrees (turns not given keep their value); `origin` is refused, and so
is a mix of axes and turns. `{}` clears it.

## Sources

- J. J. Craig, *Introduction to Robotics: Mechanics and Control*, 3rd ed., Pearson, 2005,
  section 2.8 (X-Y-Z fixed angles and Z-Y-X Euler angles and their inverses).

## Deviations from sources

The order (X, then Y, then Z, intrinsic) and the names are the project's own, chosen for 4th-axis
mills; the inverse is Craig's, reordered to it.

## Correctness and tests

- **Project (`ProjectTest`):** each turn alone gives the expected axes (Tilt 90 → Z = -Y, Lean
  90 → Z = +X, Spin 90 → X = +Y); Lean is about the tilted Y and Spin about the new Z; turns
  within their ranges read back as given, at the gimbal (tool axis along X) the read turns give
  the same axes; any face normal with an X across it reads back to itself. Round trip writes a
  zero origin; an older file's origin is dropped on load and the frame is a pure rotation.
- **Commands (`EditsTest`):** turns in degrees, a turn not given kept, the work offset kept,
  `origin` and axes with turns refused, `{}` clears.
- **Document (`GenerateTest`):** on the 4th-axis mill the front face posts `A-90.`, the same
  program from Tilt 90 as from its axes, and again from an older file whose origin is dropped.
  An own work offset is measured at the WCS origin.
- **GUI (`gui.operation_orientation`):** on the 3+2 plate, Z ⟂ face on the front face turns the
  tool axis to -Y with the origin at the WCS origin and Tilt 90 shown; a typed Tilt 45 turns it
  about X; Reset orientation clears it; there are no Origin fields.

## Known limitations

- Three turns cannot show every orientation uniquely: with the tool axis along WCS X, Tilt and
  Spin are one turn and Tilt reads 0.
- An operation's frame can no longer be put at a feature: heights measured from the frame origin
  are now from the WCS origin. Heights from the part, stock or a picked feature are unchanged.
