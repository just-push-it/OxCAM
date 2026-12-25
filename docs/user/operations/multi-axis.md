# Multi-axis and rotary work

OxCAM cuts around a part on a mill's 4th axis (A, turning about X) and on a lathe's C axis with
live tools. It also indexes the machine for one operation (3+2 work) and repeats operations
around the A axis with a pattern. The wrapped and 5-axis operations are under
**Setup > Add Operation > Multi-axis**:

| Operation | What it is for |
| --- | --- |
| [Wrapped pocket](#wrapped-pocket) | Clears the recesses of a turned part, turning the part under the tool. |
| [Wrapped contour](#wrapped-contour) | Follows edges or a slot's floor wrapped around the part. |
| [5-axis finishing](#5-axis-finishing) | Finishes surfaces with a ball end mill whose axis tilts along the path. |
| [5-axis swarf](#5-axis-swarf) | Cuts ruled walls with the side of the tool. |

The tabs every operation has, the tool, the speeds and feeds and the collision check are
described in [Operations](../operations.md).

## Before you start on a 4th axis

The wrapped operations turn the part about the setup's WCS X axis. Check the setup:

- Its machine has a rotary axis (a 4th-axis mill, or a 5-axis machine). A wrapped operation on a
  machine without one has no toolpath, and the message names the machine. See
  [Machines](../machines.md).
- The WCS X axis lies on the rotary axis, with the origin on it. See [Setups](../setups.md). A
  wrapped pocket on a part that lies across the axis is refused: *the part does not go around
  the WCS X axis (the rotary axis)*.
- Round, tube or hex bar stock of a fixed size lies on the WCS X axis. Bar stock off the axis is
  refused. With a stock model, the stock's radius is its largest radius about the axis. With any
  other stock it is the part's largest radius plus the stock's side offset. See
  [Stock and workholding](../stock-and-workholding.md).

A rotary axis is **Continuous** or limited, set in the machine library's axis table. The
built-in 4-axis A and 5-axis C tables are continuous. On a limited axis, a toolpath that winds
the axis past its limits is refused, with the move, the angle it reaches and the limit. One that
fits when it starts a whole turn earlier or later starts there.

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
([below](#front-and-back-limits)). The step down is the cutting preset's **Axial depth (ap)** and
the stepover its **Radial depth (ae)**, both on the **Cutting** tab. With either at 0 the
operation has no toolpath.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Radial stock to leave** | 0 mm | Material left on the walls. |
| **Axial stock to leave** | 0 mm | Material left on the floors, radially. |
| **Surface resolution** | 0 (from the tool) | Spacing of the radial height map of the part. At 0, a quarter of the tool radius, between 0.05 and 0.5 mm. |
| **Entry** | **Ramp along path** | **Ramp along path**, **Helix (circular)** or **Plunge**. Plunge needs a centre-cutting tool or a pre-drilled hole. |
| **Ramp angle** | The preset's ramp angle, else 3° | Shown with Ramp and Helix. |
| **Direction** | **Climb** | **Climb** or **Conventional**. |
| **Entry gap** | 1 mm | On the **Heights** tab: how far above the material each entry starts. See [Operations](../operations.md#heights). |

Two opposite flats on a 25 mm shaft held in a 4th-axis chuck: a wrapped pocket with a 10 mm end
mill clears both in one operation, each level at its own radius.

## Wrapped contour

Follows edges, or the floor of a slot, wrapped around the part: keyways, helical grooves, cam
tracks, the walls of a wrapped profile, a line to engrave. Pick the edges (open or closed) or the
slot's floor face in the **Geometry** list on the **Geometry** tab. While you pick, **Contour
mode** is **Closed** or **Open**. With **Closed**, one click on an edge on the cylinder takes its
whole outline around the rotary axis, short closing edges included, as one contour; Shift-click
takes one edge. With **Open**, click the edges one after another, then press Enter or **Finish**.

A slot as wide as the tool is cut on its centreline. A ball groove as wide as the ball at its
rim is cut on its middle. A wider slot gets offset passes inside its walls, the preset's ae
apart, until it is cleared. A slot narrower than the tool is refused.

The tool cuts in levels from the stock down, the preset's ap apart, and follows the whole track
round the part at every level. The passes keep their angles from the radius the edges are drawn
at down to the floor.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Tool position** | **On the line** | **On the line** runs the tool on the edges (a slot the tool's width, a groove, an engraved line). **Left of the line** and **Right of the line** put it a radius to one side, seen the way the edges go. A slot's floor is always cut inside its walls. |
| **Depth** | 0 mm | How far below the edges or floor the tool goes. 0: to them. Up to 100 mm. |
| **Radial stock to leave** | 0 mm | Material left on the walls. Negative down to -1 mm. |
| **Axial stock to leave** | 0 mm | Material left on the floor, radially. |
| **Entry** | **Plunge** | **Plunge** comes down beside the wall at the start of the lead arc, where there is one. **Ramp along path** ramps forth and back along the start of the path, with no lead-in. |
| **Ramp angle** | The preset's ramp angle, else 3° | Shown with Ramp. |
| **Lead radius** | Half the tool diameter | Arcs onto and off a wall beside the path. There are none on the line or in a slot the tool's width. 0: straight on. |
| **Lead line length** | 0 mm | Straight approach before the lead arc. |
| **Direction** | **Climb** | Beside a wall, which way the tool goes along it. On the line it goes the way the edges go. |
| **Entry gap** | 1 mm | On the **Heights** tab: how far above the material each entry starts. See [Operations](../operations.md#heights). |

Which way the edges go: an open curve runs from its end at the lower X (on a lathe, Z), a closed
one counter-clockwise seen from outside the part, and one that goes around the part with the
angle.

A 6 mm keyway 20 mm long on a 30 mm shaft: pick the keyway's floor, use a 6 mm end mill, and the
tool runs down the centreline in levels to the floor.

Messages a wrapped contour gives, each naming the edges or slot it is about:

| Message | What to do |
| --- | --- |
| *select the edges to follow, or a slot's floor, around the part* | Nothing is picked on the **Geometry** tab. |
| *is narrower than the tool: use a smaller tool* | The slot is narrower than the tool, or than the tool plus the radial stock to leave. |
| *is … mm narrower than the tool: it cuts … mm into each wall* (warning) | The slot is a hair narrower than the tool, so the tool runs down its middle. |
| *is wider than the tool: set the cutting preset's radial depth (ae) to step across it* | The slot needs offset passes and ae is 0. |
| *material is left between the passes: set the preset's radial depth (ae) below the tool's radius* (warning) | ae is too large for the passes in a wide slot to meet. |
| *Radial stock to leave is more negative than the tool's radius at its edge* | Raise **Radial stock to leave**. |
| *no room for the tool beside it: use a smaller tool or another Tool position* (warning) | Beside the edges there is no room for the tool. |
| *no room for leads beside the wall, left out: lower Lead radius* (warning) | The leads did not fit and were left out. |
| *nothing to cut: the stock is not above its floor: raise Depth* (warning) | The stock the earlier operations left is already down to the floor. |
| *Depth reaches the rotary axis* | Lower **Depth** below the value the message gives. |
| *reaches the rotary axis: select edges around the part* | A picked edge touches the axis. |
| *the tool is too wide to go around beside it* (a slot: *to go around it*) | A curve or slot around the part is too short for the tool. |
| *is too short to ramp into at …°: raise Ramp angle or set Entry to Plunge* | The path is too short for the ramp. |
| *its floor is not a slot's: select a slot's floor, or the edges to follow* | The picked face is not the floor of a slot. |
| *is not at one radius: it is cut Depth below its nearest point* (warning) | The edges are at varying distances from the axis. |

## Front and Back limits

Wrapped pockets, wrapped contours and 5-axis finishing have **Limits along the rotary axis** on
the **Heights** tab: a **Front** and a **Back**, each a reference plus an offset.

The **Back** is the end at the workholding (the chuck, the 4th axis's faceplate or vise). The
**Front** is the free end, towards a tailstock. The rows show which way that is, as
**Front (+X)** and **Back (−X)** on a mill, and with Z on a lathe.

| Limit | References |
| --- | --- |
| **Front** | **Front of part**, **Front of stock**, **Back of part**, **Back of stock**, **WCS zero** |
| **Back** | **Workholding face** (when the setup has a workholding), **Back of part**, **Back of stock**, **Front of part**, **Front of stock**, **WCS zero** |

**Pick** measures the limit from the face or edge you click next in the view, at its centre
along the axis. The row then shows **Picked face / edge**.

The offset goes into the range. A positive offset moves the limit towards the other one and
shortens the cut, from either end. A negative offset moves it out past its reference.

Each limit is **Open** or **Stop**:

- **Open**: the tool runs out past the limit. Inside the part, the operation treats the part as
  ending there: a pocket clears out over it and a slot runs out past it.
- **Stop**: the tool's edge stops at the limit, so the tool's centre stays a radius inside it.
  With a 6 mm end mill and a Stop at X 35, no move's centre goes below X 38. A lead, ramp or
  link that would still cross a stop makes the operation refuse to generate, saying how far past
  which limit.

A new operation has the Front at the front of the part, Open, and the Back at a Stop: the setup's
fixture clearance in front of the workholding's face, or the back of the stock when the setup has
no workholding.

Under the rows, a line gives where the limits come to, such as *Front at X50.000, Back at
X5.000*, or in red the reason they cannot be worked out. While the **Heights** tab is open, the
view shows the two limits as rings around the part, each labelled with its name and position
(*Front 12.500*).

!!! warning
    An Open Back lets the tool run out past the part towards the chuck or faceplate. Keep the
    Back at a Stop unless the part is well clear of the workholding.

## Heights on a wrapped operation

On a 4th axis the heights are radii from the rotary axis, since the WCS origin is on it. The
clearance height is at least 2 mm and the retract height at least 1 mm over the stock's radius,
whatever you set. On a lathe, the heights are radial from the largest radius of the stock the
earlier operations left.

## Collisions on wrapped and 5-axis toolpaths

**Collisions** on the **Heights** tab works differently here than on a 3-axis toolpath
([Operations](../operations.md#heights)). With **Avoid / trim**, a wrapped or 5-axis toolpath is
not trimmed: the places where the tool, shank or holder comes too close are listed on the
operation, and a toolpath that touches is not posted. **Fail** refuses the toolpath and names the
place. **Disabled** checks nothing.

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

To index for one operation without a setup of its own, use the operation's **Orientation** tab.
Every milling operation has it. On a lathe it shows for operations cut with a live tool.

| Field | What it does |
| --- | --- |
| **Orient from pick** > **Z ⟂ face** | Turns the tool axis to the outward normal of the planar face you pick next. The origin stays at the setup's WCS origin. A face that is not planar is refused. |
| **Orient from pick** > **X ∥ edge** | Turns the operation's +X about the tool axis along the straight edge you pick next. A second click on the same edge reverses X. The edge cannot be parallel to the tool axis. |
| **Tilt** | Turns the setup's WCS about its X axis. On a 4th axis it is the A index. Applied first. |
| **Lean** | Turns the tilted WCS about its Y axis, between -90° and 90°. Applied after the tilt. |
| **Spin** | Turns the operation's X and Y about the tool axis. Applied last. |
| **Reset orientation** | Clears the orientation: the operation uses the setup's WCS again. |

**Tilt**, **Lean** and **Spin** show the orientation a pick gave, and typing one turns it. The
orientation is a rotation about the setup's WCS origin and never moves the origin.

With an orientation set, the tab also shows:

- **Work offset**: **Setup (…)**, the setup's own, or one of the ranges the setup's post writes.
  A work offset of the operation's own is measured at the setup's WCS origin with the machine
  indexed to this orientation.
- **Indexed to**: the rotary positions the machine goes to, such as `A90.000°`. On a machine
  that cannot reach the orientation, the line gives the reason in red and the operation has no
  toolpath.
- **C axis**, on a lathe in place of **Indexed to**: the C position the part is turned to for a
  tool across the part, or *Along the spindle: C by the operation's holes or its Live tool axes*.

A machine without rotary axes refuses an operation that tilts the tool away from the setup's Z.
A machine that cannot reach the orientation within its rotary limits refuses it too.

On a 4th-axis mill, three pockets at 0°, 90° and 180° round a bar are one setup with three
operations, **Tilt** 0°, 90° and 180°.

## Patterns around the A axis

A pattern folder machines its operations at every instance of a linear or circular pattern. The
toolpath is generated once and copied; feeds, speeds and tool stay as the operation shows them.
Right-click a setup in the project tree and choose **New Pattern Folder**, or right-click
operations and choose **Group in Pattern**. Patterns are for mills: a lathe setup does not offer
them. [Setups](../setups.md#pattern-folders) describes pattern folders in full.

On the folder's page, set **Type** to **Circular** and the **Axis** to **4th axis (A)**. Each
instance is then indexed on A, about the WCS X axis through the WCS origin.

| Field | Default | What it does |
| --- | --- | --- |
| **Count** | 4 | Instances round the axis, the first included. |
| **Equal spacing** | On | The angle is the total the instances share out (360°: all round). Off: the angle between neighbours. |
| **Total angle** / **Angle between** | 360° | The angle, named by **Equal spacing**. |
| **Direction** | **Anticlockwise** | **Anticlockwise** or **Clockwise**, seen from the positive end of the axis. |
| **Skip** | none | Instance numbers not machined, such as `3, 5`. Instance 1 is always machined. |
| **Order** | **By operation** | **By operation** runs each operation at every instance before the next, with fewer tool changes. **By instance** runs all the operations at each instance in turn. |

Six cross holes round a 40 mm shaft: drill the one at the top, then put the drilling operation
in a pattern folder with **Count** 6 and **Equal spacing** on.

An operation with a work offset of its own on its **Orientation** tab cannot be patterned: use
the setup's work offset. A copy round the A axis that does not land the part on itself, because
the part is off the axis, is a warning on the operation, such as *instance 2 lands the part
0.566 mm from the first*. A rest-machining operation in a pattern is refused when two instances
come within a tool diameter of each other.

**Setup Z** and **Picked** (a cylindrical face or a circular edge) are the other axes, for bolt
circles on a 3-axis mill.

## 5-axis finishing and swarf

Both are simultaneous 5-axis operations for a milling machine. On a lathe they are refused:
*multi-axis milling needs a milling machine*. On a mill without rotary axes the program is
refused: *the toolpath tilts the tool; this machine has no rotary axes*. Both report the places
where the flutes or shank come closer to the part than **Shank clearance** in the operation's
warnings and do not move the tool to avoid them. Check them in the
[simulation](../simulation.md).

### 5-axis finishing

Finishes surfaces with a ball end mill on the passes of
[3D parallel finishing](milling-3d.md#3d-parallel-finishing), with the tool axis tilting along
the path to reach under overhangs or to use a shorter tool. Any other tool is refused. The
stepover is the cutting preset's **Radial depth (ae)** unless a **Scallop height** sets it.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Scallop height** | 0 | Sets the stepover. 0: the stepover is the preset's ae. |
| **Pass angle** | 0° | Direction of the passes, measured from the X axis. |
| **Sample spacing** | 0 (from the tool) | Spacing of the points along each pass. Smaller follows small details and takes longer. |
| **Stock to leave** | 0 mm | Material left on the surface. Negative, down to -1 mm, cuts below it. |
| **Pattern** | **Zig-zag** | **Zig-zag** cuts both ways. **One way** cuts every pass in the same direction and returns above the part. |
| **Tool axis** | **Lead / tilt to the surface normal** | How the tool axis is set along the path. See the next table. |
| **Largest tilt from Z** | 60° | A tool axis steeper than this is held at this angle from the WCS Z axis. Up to 120°. |
| **Shank clearance** | 0.2 mm | Gap the flutes and shank must keep from the part. Points that come closer are reported. |

| Tool axis | Fields shown | The axis |
| --- | --- | --- |
| **Lead / tilt to the surface normal** | **Lead angle** (0°), towards the feed direction, and **Tilt angle** (0°), to the left of the feed direction. Each from -89° to 89°. | Tilted from the surface normal by the two angles. With both at 0 the tool points along the normal. |
| **Fixed direction** | **Fixed: tilt from Z** (0°), the axis's angle from the WCS Z axis, and **Fixed: direction from X** (0°), the direction it leans towards, from the X axis. | One direction for the whole path. |
| **Away from a point** | **Point X**, **Point Y**, **Point Z** (0 mm each), in the WCS. | Points from the point through the tool. |
| **Towards a point** | **Point X**, **Point Y**, **Point Z** (0 mm each), in the WCS. | Points from the tool to the point. |

5-axis finishing has [Front and Back limits](#front-and-back-limits): at a Stop the ball's centre
stays a radius inside the limit. Limits that leave no room give *the Front and Back limits leave
no room for the tool*. It has no leads, machining boundary, rest machining or smoothing.

Two warnings name the places to look at: *The tilted flutes cut into the part* and *The tool's
shank comes within the operation's clearance of the part*. Reduce the tilt, change the **Tool
axis**, or use a tool that reaches further.

### 5-axis swarf

Cuts ruled walls (drafted, tapered or twisted) with the side of a flat, bull-nose or ball end
mill, the tool axis along each ruling. Nothing else sets the tool axis: a wall the tool cannot
follow within the limits below is refused.

Pick the wall faces in the **Walls** list on the **Geometry** tab. A flat face facing up, within
45° of the tool axis, is taken as the floor the tool stays above. Pick one floor at most, and
faces only.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Depth passes** | 1 | Passes down the walls along their rulings, each an equal share of the wall's height, the deepest last. Up to 50. |
| **Axis offset** | 0 mm | How far the tool's end stays above the floor, or above the walls' bottom edges without a floor, along the tool axis. Negative runs past the edges, as for a wall open at the bottom. |
| **Stock to leave** | 0 mm | Material left on the walls. Negative down to -1 mm. |
| **Ruling tolerance** | 0.01 mm | How far a wall may stray from straight rulings, and the side of the tool from a twisted wall between the ends of its rulings. Walls beyond it are refused. |
| **Largest tilt from Z** | 60° | Walls whose rulings lean further than this from the Z axis are refused. |
| **Lead line length** | 2 mm | The tool comes down its axis this far off the wall, along the wall's normal, then leads onto the wall and off it again at the lead feed. |
| **Direction** | **Climb** | **Climb** or **Conventional**. |
| **Shank clearance** | 0.2 mm | Gap the flutes and shank must keep from the part. Positions that come closer are reported. |

Swarf refuses walls that meet in an inside corner sharper than the tool (give the corner a radius
of at least the tool radius), walls that meet in a knife edge, a wall that leans more than
**Largest tilt from Z**, and walls that twist more than **Ruling tolerance** allows. Each
message gives the place.

It warns when the walls are taller than the tool's flute length, when the walls are twisted
within the tolerance (with how much extra the tool leaves on them and how far it cuts in), and when the tool's end
cuts into the part or its shank comes within **Shank clearance**.
