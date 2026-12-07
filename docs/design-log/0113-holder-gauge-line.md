# DL-0113: A holder's gauge line below the top of its outline

- **Status:** implemented
- **Module:** libs/tooling (`Holder::gaugeLine`, `gaugeHeight`, `outsideSpindle`, Fusion import),
  libs/sim (`ToolShape::fromTool`), libs/strategies (`Avoid`), libs/cad (`HolderOutlineOptions`),
  apps/opencam-gui (holder editor, `ToolProfileView`, `HolderImportDialog`),
  `schemas/toollib.v5.schema.json`
- **Patent gate:** low. Where a holder seats in the spindle is a dimension the user gives; cutting
  an outline at a height is elementary geometry.
- **Author(s):** OxCAM contributors

## Problem

A milling holder is a revolved outline from its tool face (height 0) upwards. Its gauge line, the
face that seats against the spindle, was always the top of the outline. Holders are often
modelled with their taper (from a catalogue drawing, a vendor's STEP file, a Fusion library), so
the gauge line is partway up the outline, at the flange face. Taken as the top, every gauge
length (the machine's G43 length, the simulation's assembly, the post's tool table) was long by
the taper's height, and the taper took part in collision checks though it sits inside the spindle.

## Approach

`Holder::gaugeLine` is an optional height above the tool face, in mm. Unset, the gauge line is the
top of the outline, so holders without one behave exactly as before. `gaugeHeight()` gives it
either way, and `gaugeLength` and `stickoutForGauge` use it. Validation asks for
0 < gauge line ≤ the outline's top.

`outsideSpindle(tolerance)` is the outline up to the gauge line: the outline is discretized, each
point at or below the gauge line kept, each segment crossing it cut at the crossing (linear
interpolation), and the result closed to the axis at the last kept height. With no gauge line it
is the discretized outline. The tool shape the simulation and collision checks build
(`ToolShape::fromTool`) and the holder bands that avoidance builds (`Avoid`) take this instead of
the whole outline, so the taper never collides and the shape's top is the gauge length.

The tool library file (version 5) writes `gauge_line` in the file's length unit, only when set.
Version 4 files have none and load unchanged.

Import STEP may keep the outline above the gauge line (`HolderOutlineOptions::keepAbove`): the
outline runs to the model's far end and `length` only places the gauge line. A Fusion holder's
`gaugeLength`, when it is above 0 and below the top of its segments, becomes the gauge line.

The holder editor has a **Gauge line** field, **Set at selected point** (the selected outline
row's height) and **Top** (none of its own). The preview draws the gauge line dashed and the
outline above it lighter. Selecting outline rows highlights each row's point and the segment to
the next point (the last row: from the one before); a click on a point or segment in the preview
selects its row.

## Sources

- ISO 7388-1:2007, *Tool shanks with 7/24 taper for automatic tool changers*: the gauge line of a
  steep-taper shank is at the flange face, the taper above it in the spindle.

## Deviations from sources

None: the gauge line is a height the user (or the imported file) gives; no standard dimension is
looked up.

## Correctness and tests

- `[tooling][gauge_line]`: gauge length and stickout with a gauge line below the top; the outline
  outside the spindle at a step and partway up a taper; validation; files of version 5 and 4,
  mm and inch; Fusion's `gaugeLength`.
- `[sim][collision][gauge_line]`: the tool shape stops at the gauge line, and a wall that only a
  ring above it would reach gives no collision.
- `RevolveTest`: `keepAbove` keeps the outline to the model's end.
- `gui.holder_editor`: row highlights, a click in the preview, Set at selected point, typing, Top,
  the list, the summary and the dashed line drawn.

No toolpath changes from existing inputs: no holder had a gauge line before.

## Known limitations

- Turning holders have no gauge line; the field is hidden for them.
- Editing the outline does not move the gauge line: one left outside the outline's height is
  reported by validation.
