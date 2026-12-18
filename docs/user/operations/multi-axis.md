# Multi-axis and rotary work

OxCAM cuts around a part on a mill's 4th axis (A, turning about X) and on a lathe's C axis with
live tools. It also indexes the machine for one operation (3+2 work) and repeats operations
around the A axis with a pattern. The wrapped and 5-axis operations are under
**Setup > Add Operation > Multi-axis**.

## Before you start on a 4th axis

The wrapped operations turn the part about the setup's WCS X axis. Check the setup:

- its machine has a rotary axis (a 4th-axis mill, or a 5-axis machine). A wrapped operation on a
  machine without one refuses to generate and names the machine. See [Machines](../machines.md).
- the WCS X axis lies on the rotary axis, with the origin on it. See [Setups](../setups.md).
- round, tube or hex bar stock of a fixed size lies on the WCS X axis. Bar stock off the axis is
  refused. With a stock model, the stock's radius is its largest radius about the axis; with any
  other stock, the part's. See [Stock and workholding](../stock-and-workholding.md).

On a lathe, the setup's machine needs live tooling: a wrapped operation on a lathe without it is
refused. The operation goes about the spindle axis (WCS Z there), and it cuts only the stock the
earlier operations left, so a wrapped slot after a turned neck does not clear air around the
neck.

## Wrapped pocket

Clears the recesses of a turned part (flats, slots, engraved features) between the stock's radius
and the part, turning the part under the tool. Each radial level, from the stock down to the
deepest floor, is unrolled flat at its own radius, pocketed and wrapped back, so offsets are exact
at the floor. Flat-bottomed floors get a level of their own.

There is no geometry to pick: it clears every recess between the **Front** and **Back** limits
(below). The step down is the cutting preset's **Axial depth (ap)** and the stepover its
**Radial depth (ae)**, both on the **Cutting** tab.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Radial stock to leave** | 0 mm | Material left on the walls. |
| **Axial stock to leave** | 0 mm | Material left on the floors, radially. |
| **Height map resolution** | 0 (from the tool) | Spacing of the radial height map of the part. |
| **Entry** | **Ramp along path** | **Ramp along path**, **Helix (circular)** or **Plunge**. |
| **Ramp angle** | The preset's ramp angle | Shown with Ramp and Helix. |
| **Direction** | **Climb** | |

Two opposite flats on a 25 mm shaft held in a 4th-axis chuck: a wrapped pocket with a 10 mm end
mill clears both in one operation, each level at its own radius.

## Wrapped contour

Follows edges, or the floor of a slot, wrapped around the part: keyways, helical grooves, cam
tracks, the walls of a wrapped profile, a line to engrave. Pick the edges (open or closed) or the
slot's floor face on the **Geometry** tab. A slot as wide as the tool is cut on its centreline; a
wider one with offset passes inside its walls, the preset's ae apart, until it is cleared. A slot
narrower than the tool is refused.

The tool cuts in levels from the stock down, the preset's ap apart.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Tool position** | **On the line** | **On the line** runs the tool on the edges (a slot the tool's width, a groove, an engraved line). **Left of the line** and **Right of the line** put it a radius to one side, seen the way the edges go. A slot's floor is always cut inside its walls. |
| **Depth** | 0 mm | How far below the edges or floor the tool goes. 0: to them. |
| **Radial stock to leave** | 0 mm | On the walls. Down to -1 mm. |
| **Axial stock to leave** | 0 mm | On the floor, radially. |
| **Entry** | **Plunge** | **Plunge** comes down beside the wall at the start of the lead arc. **Ramp along the path** ramps forth and back along the start of the path, with no lead-in. |
| **Ramp angle** | The preset's ramp angle | Shown with Ramp. |
| **Lead radius** | Half the tool diameter | Arcs onto and off a wall beside the path. None on the line or in a slot the tool's width. 0: straight on. |
| **Lead line length** | 0 mm | Straight approach before the lead arc. |
| **Direction** | **Climb** | Beside a wall, which way the tool goes along it. On the line it goes the way the edges go. |

Which way the edges go: an open curve runs from its end at the lower X (on a lathe, Z), a closed
one counter-clockwise seen from outside the part, and one that goes around the part with the
angle.

A 6 mm keyway 20 mm long on a 30 mm shaft: pick the keyway's floor, use a 6 mm end mill, and the
tool runs down the centreline in levels to the floor.

## Front and Back limits

Wrapped pockets, wrapped contours and 5-axis finishing have **Limits along the rotary axis** on
the **Heights** tab: a **Front** and a **Back**, each a reference plus an offset.

The **Back** is the end at the workholding (the chuck, the 4th axis's faceplate or vise). The
**Front** is the free end, towards a tailstock. The rows show which way that is, as
**Front (+X)** and **Back (−X)**.

Each limit has a reference: **Front of part**, **Back of part**, **Front of stock**,
**Back of stock**, **Workholding face**, **WCS zero**, or **Picked face / edge** (with **Pick**).
The offset goes into the range: a positive offset always shortens the cut, from either end.

Each limit is **Open** or **Stop**:

- **Open**: the tool runs out past the limit. Inside the part, the operation treats the part as
  ending there: a pocket clears out over it and a slot runs out past it.
- **Stop**: the tool's edge, not its centre, stops at the limit. With a 6 mm end mill and a Stop
  at X 35, no move's centre goes below X 38. A lead, ramp or link that would still cross a stop
  makes the operation refuse to generate, saying how far past which limit.

A new operation has the Front at the front of the part, Open, and the Back at a Stop: the setup's
fixture clearance in front of the workholding's face, or the back of the stock when the setup has
no workholding.

!!! warning
    An Open Back lets the tool run out past the part towards the chuck or faceplate. Keep the
    Back at a Stop unless the part stands well clear of the workholding.

## Heights on a wrapped operation

On a 4th axis the heights are radii from the rotary axis, since the WCS origin is on it. The
clearance height is at least 2 mm and the retract height at least 1 mm over the stock's radius,
whatever you set. On a lathe, the heights are radial from the largest radius of the stock the
earlier operations left.

## Feeds and the program

The feeds of a wrapped operation are along the tool tip, as you set them. How they reach the
machine depends on the control and the post: on a 4th axis without tool centre point control the
program gives each rotary move its time (inverse time, G93); on a lathe the feed is at the
floor's radius under cylindrical interpolation. The posts' pages describe what each writes: see
[Post processors](../posts/README.md).

## Indexed (3+2) work

A setup whose WCS Z is tilted from the machine's indexes the rotary axes once, so the tool points
down the WCS Z, and runs ordinary 3-axis toolpaths there. Set the WCS on the setup's page: see
[Setups](../setups.md).

To index for one operation without a setup of its own, use the operation's **Orientation** tab:

- **Orient from pick**: **Z ⟂ face** turns the tool axis to the outward normal of a planar face
  (the selected one, or the next you pick). **X ∥ edge** turns the operation's X along a straight
  edge; a second click on the same edge reverses it. The origin stays at the setup's WCS origin.
- **Tilt**, **Lean** and **Spin** type the same turn as angles. **Tilt** turns the setup's WCS
  about its X axis first; on a 4th axis it is the A index. **Lean** turns about the tilted Y,
  between -90° and 90°. **Spin** turns X and Y about the tool axis, last.
- **Reset orientation** clears it: the operation uses the setup's WCS again.

With an orientation set, the tab shows the **Work offset** (the setup's, or one of the operation's
own, measured at the setup's WCS origin with the machine indexed to this orientation) and
**Indexed to**, the rotary positions the machine goes to, such as `A90.000°`. On a lathe it shows
the **C axis** position the part is turned to.

A machine without rotary axes refuses an operation that tilts the tool away from the setup's Z.
A machine that cannot reach the orientation within its rotary limits refuses it too, and the
**Indexed to** line says so in red.

On a 4th-axis mill, three pockets at 0°, 90° and 180° round a bar are one setup with three
operations, **Tilt** 0°, 90° and 180°.

## Patterns around the A axis

A pattern folder machines its operations at every instance of a linear or circular pattern. The
toolpath is generated once and copied; feeds, speeds and tool stay as the operation shows them.
Right-click a setup in the project tree and choose **New Pattern Folder**, or right-click
operations and choose **Group in Pattern**. Patterns are for mills: a lathe setup does not offer
them.

On the folder's page, set **Type** to **Circular** and the **Axis** to **4th axis (A)**. Each
instance is then indexed on A, about the WCS X axis through the WCS origin.

| Field | Default | What it does |
| --- | --- | --- |
| **Count** | 4 | Instances round the axis, the first included. |
| **Equal spacing** | On | The angle is the total the instances share out (360°: all round). Off: the angle between neighbours. |
| **Total angle** / **Angle between** | 360° | |
| **Direction** | **Anticlockwise** | Seen from the positive end of the axis. |
| **Skip** | none | Instance numbers not machined, such as `3, 5`. Instance 1 is always machined. |
| **Order** | **By operation** | **By operation** runs each operation at every instance before the next, with fewer tool changes. **By instance** runs all the operations at each instance in turn. |

Six cross holes round a 40 mm shaft: drill the one at the top, then put the drilling operation
in a pattern folder with **Count** 6 and **Equal spacing** on.

An operation with a work offset of its own on its **Orientation** tab cannot be patterned: use
the setup's work offset. A rest-machining operation in a pattern is refused when two instances
come within a tool diameter of each other.

**Setup Z** and **Picked** (a cylindrical face or a circular edge) are the other axes, for bolt
circles on a 3-axis mill.

## 5-axis finishing and swarf

These need a 5-axis milling machine; they are refused on a lathe. Both report the places where
the flutes or shank come closer to the part than **Shank clearance** (0.2 mm) in the operation's
warnings and do not move the tool to avoid them. Check them in the
[simulation](../simulation.md).

**5-axis finishing** finishes surfaces with a ball end mill (no other tool) on the passes of
parallel finishing, with the tool axis tilting along the path. **Tool axis** sets how: **Lead /
tilt to the surface normal** (with **Lead angle** and **Tilt angle**), **Fixed direction** (with
**Fixed: tilt from Z** and **Fixed: direction from X**), **Away from a point** or **Towards a
point** (with **Point X**, **Point Y**, **Point Z**). **Largest tilt from Z** (60°) limits it. The
other settings are those of [3D parallel finishing](milling-3d.md), and it has Front and Back
limits.

**5-axis swarf** cuts ruled walls (drafted, tapered or twisted) with the side of a flat,
bull-nose or ball end mill, the tool axis along each ruling. Pick the walls on the **Geometry**
tab, and a flat floor facing up if the tool should stay above it. **Depth passes** (1) splits the
wall's height; **Axis offset** (0 mm) is how far the tool's end stays above the floor or the
walls' bottom edges; **Ruling tolerance** (0.01 mm) and **Largest tilt from Z** (60°) refuse
walls that are not ruled closely enough or lean too far; **Lead distance** (2 mm) is how far off
the wall the tool comes down.
