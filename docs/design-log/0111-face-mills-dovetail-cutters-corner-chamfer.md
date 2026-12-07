# DL-0111: Face mills, dovetail cutters, and an end mill's corner chamfer

- **Status:** implemented
- **Module:** libs/tooling (`ToolType::FaceMill`, `ToolType::Dovetail`,
  `MillGeometry::cornerChamfer`, `taperAngle`, `bodyLength`, `toolProfile`,
  `importFusionTools`), libs/document (`generateToolpath`), libs/strategies (`Cutter`),
  apps/opencam-gui (`ToolLibraryDialog`), `schemas/toollib.v3.schema.json`
- **Patent gate:** low. These are descriptions of cutter shapes: a revolved outline made of
  lines and one tangent arc. No machining method is added.
- **Author(s):** OxCAM contributors

## Problem

The tool types had no face mill and no dovetail cutter, and an end mill's corner was sharp or
round, never chamfered. The import of DL-0110 left such tools out, or brought a square-shoulder
face mill in as a bull-nose end mill. A probe was left out as well, although OxCAM has probes.

## Approach

### An end mill's corner chamfer

A flat end mill has a **corner chamfer**: the size of a 45° chamfer at its corner, the same
along the bottom and up the side; 0 is a sharp corner. The outline has it, so the simulation
shows the chamfer the tool leaves between a floor and a wall.

Toolpaths are laid out as for a sharp corner: 2D strategies use the diameter, 3D strategies the
flat-bottom cylinder. That cylinder contains the real tool, so nothing is cut that should stay;
material is left where the chamfer is, as with a corner radius in a 2D operation.

### Face mill

| Value | Meaning |
|---|---|
| Diameter | the cutting diameter at the bottom, which the cutter is named by and its spindle speed follows from |
| Edge height (`fluteLength`) | the height of the cutting edge: the deepest cut |
| Lead angle (`taperAngle`) | how far the edge leans out from a square shoulder going up: 45° for most face mills, 0 for a square shoulder |
| Corner radius | between the bottom and the edge; 0 is sharp |
| Body height (`bodyLength`) | the cutter body's height from the bottom, at the widest diameter; 0 is the edge's height |
| Shank diameter | the arbor above the body |

The widest diameter follows: `diameter + 2 × edge height × tan(lead angle)`. The editor shows
it beside the values it comes from.

The outline: the flat bottom to the corner, an arc of the corner radius tangent to the bottom
and to the edge, the edge up to its height, the body at the widest diameter, then the arbor.
With turn `θ = 90° − lead angle`, the arc starts `rc × tan(θ / 2)` before the sharp corner and ends
that far up the edge; the diameter is measured at the sharp corner.

**A face mill with a lead angle is laid out by its theoretical corner**: the point where its
bottom and its leaning edge meet when both are extended. That corner is at the diameter, so
every operation lays the cutter out as a sharp-cornered end mill of its diameter: 2D strategies
use the diameter, 3D strategies the flat-bottom cylinder, whatever the corner radius. This is
the same rule as for the corner chamfer. It is the maintainer's choice (2026-12-06): the
corner is where the cutter's floor ends, and no operation refuses the tool.

Above its bottom such a cutter is wider than the cylinder it is laid out as, by what the edge
leans out. Beside a wall taller than the corner radius it cuts into the wall; the simulation
and the collision check use the true outline and show it. Laying a toolpath out by where the
leaning edge touches is left for later, as an option of the operations.

With a lead angle of 0 the cutter is a cylinder with a corner radius, and is laid out as a
bull-nose end mill of its diameter.

A new face mill's default preset steps down by half its diameter, as an end mill's does, but
not by more than its edge height; a dovetail cutter's likewise by not more than its cutting
height. It is a value of the preset like any other, shown and changed there.

### Dovetail cutter

| Value | Meaning |
|---|---|
| Diameter | the widest, at the bottom |
| Cutting height (`fluteLength`) | from the bottom to the top of the edge |
| Dovetail angle | between the bottom and the edge, which the cutter is named by: 60° for a 60° dovetail cutter. Stored as `taperAngle`, the edge's lean inwards from the axis: 90° less this |
| Corner radius | at the bottom corner; the diameter is measured over it |
| Neck diameter and length | optional, as on an end mill; not wider than the cutter's top |

The outline: the bottom, an arc of the corner radius from the bottom round to the edge (a sweep
of `90° + a`, with `a` the edge's angle from the axis), the edge up to the cutting height, then the neck or the shank. The radius at
the top is `r − rc + rc cos a − (h − rc (1 + sin a)) tan a`.

Toolpaths are laid out with the diameter, which is the widest: 2D operations take it, like a
slot cutter. Nothing knows that it undercuts; entering and leaving the cut clear of the
overhang is the user's, as with a slot cutter. 3D strategies do not take it.

### The angle's names

Each type shows the angle under the name and from the line its users know it by. A face mill
has a **lead angle**, from a square shoulder: 0° is a square shoulder, 45° the usual face
mill. A dovetail cutter has a **dovetail angle**, between its bottom and its edge: the figure
in its name. One stored value serves both, `taperAngle` (`taper_angle_deg` in the file): the
edge's angle from the tool's axis, which is the lead angle as it is and 90° less the dovetail
angle. The editor converts for the dovetail cutter; the checks' messages use each type's name.

### In the file

`corner_chamfer`, `taper_angle_deg` and `body_length` in a tool's `geometry`, each left out at
0, so tools from before this entry are written as they were. Tool types `face_mill` and
`dovetail_cutter`.

### Import (DL-0110)

| In the file | In OxCAM |
|---|---|
| `face mill`: `DC`, `LCF`, `TA`, `RE`, `shoulder-length` (where taller than the edge) | face mill: diameter, edge height, lead angle, corner radius, body height |
| `face mill`: `DCX`, `shoulder-diameter` | each compared with the widest diameter the angle and height give, which the cutter body has here; a note when they differ by more than 0.1 % |
| `dovetail mill`: `DC`, `LCF`, `TA`, `RE` | dovetail cutter: diameter, cutting height, the edge's angle from the axis, corner radius |
| `probe`: `DC`, `SFDM` | probe: stylus ball and stem diameters |

A probe's stylus length, body diameter, overall length and trigger offset are not in the file.
They stay 0, a note asks for them, and the library reports the probe until they are set, as it
does for a thread mill without a pitch. Nothing is made up. (Superseded by DL-0112: the stylus
length comes from `LB`, and the body and trigger offset are a new probe's, with a note.)

In the libraries read, the dovetail's `shoulder-diameter` is its diameter at the top of the
edge: it matches the formula above to the last digit, which is how the corner radius's place in
the diameter was settled.

## Sources

- The shapes are elementary geometry: a line meeting a line with a tangent arc between them.
- The import's names and their meanings: the maintainer's exported tool libraries, under
  [IP-POLICY.md](../ip/IP-POLICY.md), "Importing a user's own data", as in DL-0110. Two face
  mills with a 45° edge, two with a square shoulder, one dovetail cutter and one probe were in
  them; their `DCX` and `shoulder-diameter` values agree with the formulas here.

## Deviations from sources

None.

## Correctness and tests

- `tests/unit/tooling/ToolTest.cpp`: the outline's radius at given heights for an end mill with
  a corner chamfer, a face mill (square, leaning, with a corner radius) and a dovetail cutter
  (with and without a corner radius); what each type's check refuses; every default tool is
  valid and has an outline.
- `tests/unit/tooling/LibraryIoTest.cpp`: the three values and the two types in the file, left
  out at 0.
- `tests/unit/tooling/FusionImportTest.cpp`: face mills, a dovetail cutter and a probe as the
  file states them; the note for a widest diameter that disagrees.
- `tests/unit/document/GenerateTest.cpp`: Facing, a pocket and a contour with a face mill that
  has a lead angle cut where they do with a flat end mill of its diameter.
- `tests/unit/strategies/SurfaceTest.cpp`: the 3D cutter of a face mill is a sharp cylinder with
  a lead angle, and has its corner radius with a square shoulder.

`kToolpathRevision` is not bumped: no existing tool cuts differently.

## Known limitations

- No operation knows that a face mill with a lead angle is wider above its bottom: beside a
  wall it cuts into the wall. The collision check and the simulation use the true outline and
  show it. An option to lay the toolpath out by where the edge touches is not there yet.
- With a lead angle the corner radius is not counted in 3D strategies: they leave its material
  at the foot of a slope, as with the corner chamfer.
- A facing stepover is a share of the diameter, which is the flat bottom's: the leaning edge's
  extra width is not counted on.
- A corner chamfer is 45° only, and only flat end mills have one.
- The 3D strategies treat a chamfered end mill as sharp-cornered, so they leave the chamfer's
  material at the foot of a wall and on slopes.
- Posts get a tool's diameter and corner radius, not the new values.
