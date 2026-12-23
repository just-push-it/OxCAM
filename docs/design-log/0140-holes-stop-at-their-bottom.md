# DL-0140: Hole operations stop at the hole's bottom

- **Status:** implemented
- **Module:** libs/strategies (defaults), libs/cad (Features), libs/document (reading earlier files)
- **Patent gate:** low (canned cycles, and the faces at the end of a hole)
- **Author(s):** OxCAM contributors

## Problem

Two things cut deeper than the user asked (#539).

- A new Drilling operation went to the drill's full diameter, so its point went deeper than the hole's
  bottom, and 1 mm past a through hole. A new Bore went 0.5 mm past.
- The end of a slot that does not go through was taken for a through hole. A hole counted as blind only
  when its floor was inside its circle, and a slot's floor runs on along the slot. Breakthrough went into
  the floor.

## Approach

**Defaults.** Breakthrough is 0 for Drilling and Bore, and Drilling's Depth is Tip: the point ends at the
hole's bottom, in blind and through holes.

**Blind or through.** A hole open at both ends by the old rule is blind when a flat face across its axis,
turned up towards the tool, lies at its bottom under any part of its circle, however far it runs on
(`closureAt`, `anyFloor`). A face that only touches the circle, within 0.001 mm, is beside the hole.

Only the bottom, seen from the tool axis, is looked at this way. A face over the top of a hole is as
before, so the holes an operation can take do not change.

**Files of earlier versions.** The project format is version 6. A file leaves out a parameter at its
default, so opening an older one writes the old values in (`migrateHoleBreakthrough`), where they show
and can be changed: Breakthrough 1 and Full diameter for Drilling, Breakthrough 0.5 for Bore.

## Correctness and tests

- `HoleSpanTest`: `hole_ends.step` has a blind slot, a through hole, a hole opening into a slot in the
  underside, one half on a floor, one half down from a step, a sloped floor and a drill's point.
  `stacked_plates.step` has a plate lying on another, two bodies: a hole through the upper one only
  is blind, and one through both is through.
- `HoleEndsTest`: how deep each operation goes with the defaults and with a Breakthrough, and files of
  earlier versions.

## Known limitations

A floor that is not flat across the axis (sloped, or rounded at its edge) does not make a hole blind,
except a drill's point.
