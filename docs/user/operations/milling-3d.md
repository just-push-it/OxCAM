# 3D milling

The 3D operations machine the setup's part as a surface: moulds, fillets, drafted walls, sculpted
tops. Add them from **Setup > Add Operation > 3D**. Each one cuts with the tool along the
setup's WCS Z axis, or along the operation's own tool axis when you set one on its
**Orientation** tab ([Multi-axis and rotary work](multi-axis.md#indexed-32-work)).

| Operation | What it is for |
| --- | --- |
| [3D roughing](#3d-roughing) | Removes the bulk of the material, level by level, and leaves an allowance. |
| [3D parallel finishing](#3d-parallel-finishing) | Parallel passes that follow the surface, for shallow areas. |
| [3D contour finishing](#3d-contour-finishing) | Passes at constant heights spaced by the wall's slope, for steep walls and blends. |
| [3D waterline finishing](#3d-waterline-finishing) | Passes at constant Z levels a fixed step apart, for near-vertical walls. |
| [3D flat area finishing](#3d-flat-area-finishing) | Finishes the floors, ledges and tops to height. |
| [3D steep and shallow finishing](#3d-steep-and-shallow-finishing) | Constant-height passes on steep areas and parallel passes on shallow ones, in one operation. |
| [3D pencil finishing](#3d-pencil-finishing) | Single passes along the corners and fillets a larger tool left. |
| [3D edge break](#3d-edge-break) | A small chamfer or round on picked edges of any shape. |

A typical job on an aluminium mould half:

1. **3D roughing** with a 10 mm 3-flute end mill, leaving 0.3 mm.
2. **3D roughing** again with a 6 mm end mill and **Rest machining** on, for the corners the 10 mm
   could not reach.
3. **3D flat area finishing** with the 10 mm end mill, for the floors and ledges.
4. **3D steep and shallow finishing** with a 6 mm ball end mill, for the rest of the surface.
5. **3D pencil finishing** with a 3 mm ball end mill, **Reference tool diameter** 6 mm, for the
   fillets the 6 mm ball could not get into.

The tabs every operation has (**Cutting**, **Geometry**, **Orientation**, **Heights**,
**Settings**) are described in [Operations](../operations.md). The tool, the speeds and feeds,
the heights and the collision check work there as on any milling operation.

## Step down and stepover come from the preset

The 3D operations have no step down or stepover of their own. They take the cutting preset's
**Axial depth (ap)** as the step down and its **Radial depth (ae)** as the stepover, and you can
change both for one operation on its **Cutting** tab ([Operations](../operations.md#cutting)).
3D roughing has no Radial depth there: its stepover is the **Load limit** on its **Settings**
tab, which starts at the preset's ae.

| Operation | Uses ap | Uses ae |
| --- | --- | --- |
| 3D roughing | Step down between levels | The **Load limit**'s starting value |
| 3D parallel finishing | | Stepover, while **Scallop height** is 0 |
| 3D contour finishing | | |
| 3D waterline finishing | Step between the Z levels | |
| 3D flat area finishing | | Stepover of the loops on each flat |
| 3D steep and shallow finishing | Step between the constant-height passes, while **Steep scallop height** is 0 | Stepover of the parallel passes, while **Shallow scallop height** is 0 |
| 3D pencil finishing | | Stepover of the offset passes, while **Scallop height** is 0 |

An operation that needs one of them and finds it at 0 has no toolpath. The message names the
preset and the value, for example *the stepover is its radial depth ae, which is not set; set it
on the tool's preset or on the operation*.

The finishing operations can set the stepover from a **Scallop height** instead: leave it at 0 to
use ae, or set it (0.005 mm, say) to have the stepover worked out from the tool's shape.

## Tools

The **Tool** list offers every milling tool in the project. A new roughing or flat area operation
starts with the project's first flat or bull-nose end mill. The other finishing operations start
with the first ball or bull-nose end mill, and an edge break with the first chamfer mill or ball
end mill.

The surface operations work with flat, ball, bull-nose and conical tools. A **Stock to leave**
other than 0 needs a flat, ball or bull-nose tool, and a negative one cannot be larger than the
tool's corner radius. The sections below say where an operation is stricter.

## Machining boundary

On the **Geometry** tab, **Machining boundary** limits where the tool may go, seen along the tool
axis. It is **None** on a new operation: the operation machines the whole part. Every 3D
operation has it except 3D edge break.

| Machining boundary | Where the tool may go |
| --- | --- |
| **None** | Everywhere. |
| **Selected faces** | The outline of the faces you pick in the **Faces** list on this tab. With none picked: everywhere. |
| **Selected contours** | Inside closed chains of edges, or faces by their outer outline, on the part or a fixture. Pick them in the **Contours** list. One click on an edge takes its whole outline. |
| **Sketch** | Inside the closed profiles of the sketch you choose in the **Sketch** field. **New Sketch** in the **Setup** menu draws one. |
| **Part silhouette** | The part's outline. |
| **Part bounding box** | The rectangle around the part. |
| **Stock bounding box** | The rectangle around the stock. |

Picking works as on the other operations: **Select**, click in the view, then **Done** or
++esc++ ([Operations](../operations.md#geometry)). An open contour does not enclose an area. Its
row reads *open, not a boundary* and it is left out.

Several contours, or a sketch with several profiles, stack. Each outermost loop bounds an area
to machine, a loop inside it is a hole that is left alone, a loop inside that hole is an island
that is machined again, and so on. Two contours side by side are two areas, and both are
machined. Loops that touch or cross are refused, and the message says where.

With any boundary but **None**, more fields appear:

| Field | Default | What it does |
| --- | --- | --- |
| **Use contact point** | Off | Holds the boundary where the tool touches the part instead of the tool itself. On a slope a ball or bull nose touches uphill of its centre, so the passes stop where the cut reaches the line. **Containment** is then hidden. 3D roughing and flat area finishing keep the tool's flat bottom inside the boundary. |
| **Containment** | **Tool outside** | **Tool inside** keeps the whole tool inside the area: inside its outer loop and outside its holes. **Tool centred** keeps the tool's centre inside. **Tool outside** lets the tool's edge reach just past, so all of the area gets cut. |
| **Boundary offset** | 0 mm | Moves the boundary out (positive) or in (negative) before the containment or the contact point is applied. A positive offset grows the area and shrinks its holes. |

A project saved before 0.5.0 whose operation machined outside its boundary opens with a note
about that operation. Machining outside a boundary is no longer offered, so that operation does
not generate until you choose its **Containment** on the **Geometry** tab. An operation default
of yours that machined outside its boundary loses the boundary: new operations of that type
start with **None**.

With **Selected faces**, contour, waterline and steep and shallow finishing also cut only between
the highest and lowest points of those faces, unless the **Top** and **Bottom** heights on the
**Heights** tab say otherwise. Pick the fillet faces around a boss and a waterline pass finishes
only that band. Flat area finishing with **Selected faces** finishes only the flats among those
faces.

A boundary that leaves nothing gives an empty toolpath with a warning: *the selected faces leave
nothing to finish* or *the machining boundary leaves nothing to machine*.

## Rest machining

3D roughing and the finishing operations other than waterline finishing and edge break have a
**Rest machining** checkbox, off by default. With it on, the operation simulates the setup's
earlier operations and cuts only where they left material. Two fields come with it:

| Parameter | Default | What it does |
| --- | --- | --- |
| **Rest detection resolution** | 0 (from the stock size) | Spacing of the simulated stock used to find the rest. Smaller finds thinner rest and takes longer. Up to 5 mm. |
| **Thinnest rest** | 0.05 mm | Rest thinner than this is left alone, so the tool does not chase slivers. |

The rest is what the earlier operations really left, allowance included. A rest roughing pass
with a 6 mm end mill after a 10 mm one with the same **Radial stock to leave** cuts the corners
and the stairs, and leaves the walls alone.

Rest roughing judges the rest by the tool's width at each height above its tip. A bull nose
leaves a small fillet of stock at the foot of every wall and post; a rest pass with a tool whose
corner radius is as large leaves that fillet alone and cuts only the gaps and corners the larger
tool could not reach. A flat end mill after a bull nose takes the fillet.

A finishing operation that finds no rest gives an empty toolpath with the warning *no remaining
stock to finish* (flat area finishing: *no rest material on the flats*).

## Settings shared by several operations

**Surface resolution** is the spacing of the height map the passes are worked out on. Smaller
follows small details and takes longer. At 0 it comes from the tool:

| Operation | Surface resolution at 0 |
| --- | --- |
| 3D roughing, 3D flat area finishing | A quarter of the tool radius, between 0.1 and 2 mm |
| 3D contour, waterline, steep and shallow finishing | A sixth of the tool radius, between 0.05 and 1 mm |
| 3D pencil finishing | A quarter of the tool radius, between 0.05 and 0.5 mm |

Set it smaller (0.05 mm) when a small detail such as an engraved letter or a 0.5 mm fillet comes
out soft. A resolution too fine for the size of the part is refused: *height-field resolution is
too fine for the part size*.

**Sample spacing** (parallel and steep and shallow finishing) is the spacing of the points along
each parallel pass. At 0 it is an eighth of the tool radius, between 0.02 and 0.5 mm.

**Stock to leave** on a finishing operation goes all round the surface. It can be negative, down
to -1 mm, to cut below the model: an EDM electrode's spark gap, for example.

**Direction** is **Climb** (the default) or **Conventional**. In a climb cut the teeth enter the
material at full chip thickness, the usual choice on a CNC machine. Conventional is for loose
machines or hard skins. 3D roughing also has **Both**.

**Smoothing (arcs)**, on by default, writes G2/G3 arcs and long lines in place of runs of short
moves, within **Smoothing tolerance** (0.005 mm, between 0.0005 and 1 mm). Turn it off for a
control that has no arc moves. Every 3D operation has it except edge break.

**Entry gap** (3D roughing and flat area finishing, on the **Heights** tab, default 1 mm) is how
far above the material each ramp, helix or plunge starts. See
[Operations](../operations.md#heights).

**Collisions**, **Holder gap** and **Shank / neck** on the **Heights** tab check the tool, shank
and holder against the fixtures, workholding and part. See
[Operations](../operations.md#heights).

On a lathe with live tooling, the 3D operations other than edge break also show **Live tool
axes**. See [Turning](turning.md#milling-with-live-tools).

### Leads on the finishing passes

Parallel, waterline, contour, pencil and steep and shallow finishing have leads. Each takes its
radius from the tool while you leave it unset, and 0 turns it off.

| Parameter | While unset | What it does |
| --- | --- | --- |
| **Horizontal lead-in radius** | Half the tool diameter | Arc that brings the tool on to the start of each constant-height loop from the air beside it, after the vertical lead-in. 0: none. Parallel and pencil finishing do not have it. |
| **Vertical lead-in radius** | Half the tool diameter | Arc in the vertical plane that sweeps the tool down on to the start of the cut, so it does not plunge there. 0: straight down. |
| **Horizontal lead-out radius** | Half the tool diameter | Arc that turns the tool sideways off the end of each pass, before the vertical lead-out. 0: none. |
| **Vertical lead-out radius** | Half the tool diameter | Arc in the vertical plane that lifts the tool off the end of the cut, so it leaves no mark. 0: straight up. |

The leads run at the **Lead feed rate** of the **Cutting** tab.

With a machining boundary, a lead shrinks to fit inside it. One that cannot fit is left out with
the warning *leads removed where they would leave the machining boundary*. Parallel passes run
from edge to edge of their boundary, so inside one they have no leads, and a parallel pass links
to the next along the surface only where the link stays inside the boundary.

## 3D roughing

Removes the bulk of the material around the part, level by level from the top down, and leaves an
even allowance for finishing. Each level is cleared by following the remaining material with the
tool's engagement held at that of a straight cut one stepover wide, so a 10 mm end mill at a 1 mm
stepover never takes a full-width slot in a corner. The passes are arcs and straight lines that run
into one another without corners. The step down is the preset's ap, and the stepover is the
**Load limit**.

In a gap hardly wider than the tool, stock that cannot be cut within the load limit stays. Take it
with a smaller tool and [Rest machining](#rest-machining).

The levels go from the **Top** height (the stock's top unless you set it) down to the **Bottom**
height (the part's lowest point or the stock's bottom, whichever is higher).

Use an end mill (flat or bull-nose). Give the stock its real shape: roughing works from the stock
outline.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Radial stock to leave** | 0.3 mm | Material left on the walls for a later finishing operation. |
| **Axial stock to leave** | 0.3 mm | Material left on the floors. |
| **Fine step down** | 1.25 mm | Extra levels this far apart between the step-down levels, cutting only next to sloped and rounded walls, so the stairs left on fillets, chamfers and drafts are at most about this tall. 0: none. |
| **Extra levels at flat areas** | On | Where a flat lies between two step-down levels, adds a partial level at its height plus the axial stock to leave, so every flat keeps only the allowance. The step-down levels stay where the step down puts them. |
| **Order** | **Level by level** | **Area by area** cuts each area (a pocket, say) through all its levels before moving to the next. |
| **Direction** | **Climb** | **Climb**, **Conventional** or **Both**. With Both, a cut runs the other way where that saves a lift, so the tool lifts less. The pass along the walls always climbs. |
| **Largest engagement** | The angle of the Load limit | How much of the tool's edge may be in the material at any point. Typing it changes the Load limit. The feeds stay as you set them. |
| **Load limit** | The preset's Radial depth (ae), at most the tool's diameter | The stepover: the width of a straight cut at the largest engagement. Typing it changes Largest engagement. Once you type either one, the width is kept: on another tool it stays and the angle changes. Until then, both follow the radial depth of the tool's preset. A width larger than the tool's diameter is refused when generating. |
| **Smallest path radius** | 0 | The tightest turn the tool's centre makes at depth: in the clearing, the pass along the walls, the leads and the links. Sharp inside corners keep their material, and a link that cannot keep to it lifts instead. At most half the tool radius; a larger value is refused when generating. 0: no limit. |
| **Pass along walls** | On | A last pass along the walls at the radial stock to leave, which takes what the clearing left on them. Off is faster, and leaves what the clearing left on the walls for a later operation. |
| **Smallest piece** | 0.3 mm² | Pieces of material smaller than this are left uncut. A larger value means fewer lifts; a smaller one leaves less for the finishing tool. |
| **Rest machining** | Off | See [Rest machining](#rest-machining). |
| **Entry** | **Helix (circular)** | **Helix (circular)**, **Ramp along path** or **Plunge**. Plunge leaves a closed pocket uncut: after a plunge into solid stock every cut is over the Load limit. With rest machining on, the tool can still go down in a hole that is already there and clearly wider than the tool. |
| **Ramp angle** | The preset's ramp angle, else 2° | Angle of the ramp or helix, 0.1° to 45°. Shown with Helix and Ramp. |
| **Helix radius** | 80% of the tool radius | Radius of the helical entry. Shown with Helix. |
| **Smallest helix radius** | 30% of the tool radius | Where the helix or ramp does not fit a closed area, it shrinks, down to this radius. An area too small for it is left uncut. Shown with Helix and Ramp. |
| **Lead radius** | 1.27 mm | Arcs that bring the tool into each cut and take it out again, tangent to the cut. Smaller where this size does not fit. 0: none. |
| **Longest stay-down** | 20 mm | Longest move at depth from one cut to the next. A longer one lifts. A move that cuts nothing runs at the link feed; one that cuts, and keeps within the engagement limit, runs at the cutting feed. 0: lift, except for the step or two over to a cut that starts where the last one ended. |
| **Retract type** | **Minimum** | How high the tool lifts between cuts. **Minimum** lifts the lowest that is safe: just off the floor, the approach height, or over the retract height. **Full (retract height)** always goes over the retract height. |
| **Surface resolution** | 0 (from the tool) | See [above](#settings-shared-by-several-operations). |
| **Smoothing (arcs)** | On | With **Smoothing tolerance**, 0.005 mm. |

The **Settings** tab groups these under **Stock to leave**, **Levels**, **Clearing**, **Entry**,
**Linking** and **Accuracy**, in the order of the table. The **Machining boundary** is on the
**Geometry** tab, and the **Entry gap** and **Collisions** on the **Heights** tab.

Moves at depth from one cut to the next that cut nothing run at the **Link feed rate** on the
**Cutting** tab, which comes from the cutting preset's **Link feed**. Moves that cut run at the
feed rate. With a link feed of 0 a toolpath that links at depth is refused, naming the link
feed. Tools and projects saved before 0.5.0 have 0 there until you set it, and such a project
opens with a note naming each 3D roughing operation it affects.

A 4 mm step down with a 10 mm end mill leaves 4 mm stairs on a drafted wall. The fine step down
cuts those to 1.25 mm, so the finishing tool meets an even load. Raise it to 2 mm on a part with
few sloped walls to save time.

## 3D parallel finishing

Parallel passes across the part, each following the surface. Best on shallow and gently curved
areas. On steep walls the passes spread apart and leave wide scallops: finish those with
waterline or contour finishing.

A pass goes on for as long as the rounded end of the tool touches the part. At a sharp edge over a
vertical wall it rolls over the edge and stops. Walls with draft, even 1°, are cut straight down and
up. Vertical walls keep the material roughing left on them: finish them with a contour or with
steep and shallow finishing. Conical tools go down vertical walls too.

Use a ball or bull-nose end mill.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Scallop height** | 0 | Sets the stepover. 0: the stepover is the preset's ae. Up to 5 mm. |
| **Pass angle** | 0° | Direction of the passes, measured from the X axis. |
| **Sample spacing** | 0 (from the tool) | Spacing of the points along each pass. |
| **Stock to leave** | 0 mm | Material left on the surface. Negative, down to -1 mm, cuts below it. |
| **Pattern** | **Zig-zag** | **Zig-zag** cuts both ways. **One way** cuts every pass in the same direction and returns above the part. |
| **Rest machining** | Off | See [Rest machining](#rest-machining). |
| **Vertical lead-in radius**, **Horizontal lead-out radius**, **Vertical lead-out radius** | Half the tool diameter | See [Leads on the finishing passes](#leads-on-the-finishing-passes). |
| **Smoothing (arcs)** | On | With **Smoothing tolerance**, 0.005 mm. |

A 6 mm ball at a 0.005 mm scallop height steps over about 0.35 mm. Run the passes at 45° to a
part's main features so no pass runs exactly along a wall.

## 3D contour finishing

Passes around the part at constant heights, for steep walls and blends. The step between levels
follows the slope: steep walls get large steps, fillets and curved blends as many as the scallop
height needs. Walls shallower than **Shallowest wall** are left for flat or parallel finishing.

The passes run between the **Top** and **Bottom** heights: the part's top and bottom unless you
set them, or the selected faces' with a **Selected faces** boundary.

Use a ball or bull-nose end mill.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Scallop height** | 0.01 mm | The cusp left between passes. It sets the step down from the wall's slope. From 0.0005 to 5 mm. |
| **Largest step down** | 0 | Caps the step on steep walls. 0: as the scallop height allows. |
| **Shallowest wall** | 5° | Walls shallower than this do not set the step. |
| **Stock to leave** | 0 mm | Material left on the surface. Negative, down to -1 mm, cuts below it. |
| **Surface resolution** | 0 (from the tool) | See [above](#settings-shared-by-several-operations). |
| **Direction** | **Climb** | **Climb** or **Conventional**. |
| **Rest machining** | Off | See [Rest machining](#rest-machining). |
| **Horizontal lead-in radius**, **Vertical lead-in radius**, **Horizontal lead-out radius**, **Vertical lead-out radius** | Half the tool diameter | See [Leads on the finishing passes](#leads-on-the-finishing-passes). |
| **Smoothing (arcs)** | On | With **Smoothing tolerance**, 0.005 mm. |

With a 6 mm ball the default 0.01 mm scallop height puts the levels about 0.5 mm apart on a
vertical wall, closer where the wall leans back.

## 3D waterline finishing

Passes around the part at constant Z levels, the preset's ap apart, between the **Top** and
**Bottom** heights. The levels do not follow the slope, so use it on walls that are close to
vertical.

Use a ball or bull-nose end mill.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Stock to leave** | 0 mm | Material left on the surface. Negative, down to -1 mm, cuts below it. |
| **Surface resolution** | 0 (from the tool) | See [above](#settings-shared-by-several-operations). |
| **Direction** | **Climb** | **Climb** or **Conventional**. |
| **Horizontal lead-in radius**, **Vertical lead-in radius**, **Horizontal lead-out radius**, **Vertical lead-out radius** | Half the tool diameter | See [Leads on the finishing passes](#leads-on-the-finishing-passes). |
| **Smoothing (arcs)** | On | With **Smoothing tolerance**, 0.005 mm. |

Waterline finishing has no rest machining.

## 3D flat area finishing

Finishes only the flat areas (floors, ledges, tops) to their exact heights, and leaves the walls
alone. Each flat gets contour-parallel loops at its own height, the preset's ae apart. The flat
areas are finished one at a time, the nearest next, and the loops round a post follow one another
out. Flats open to the side of the stock are entered from outside it; the others by the **Entry**
you choose.

Only the flats between the **Top** and **Bottom** heights are finished: the part's top and bottom
unless you set them.

Use a tool with a flat bottom: a flat or bull-nose end mill. Any other tool is refused: *flat
areas need a tool with a flat bottom (flat or bull-nose end mill)*.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Radial stock to leave** | 0 mm | Material left on the walls next to the flats. |
| **Axial stock to leave** | 0 mm | Material left on the flats. |
| **Flat within** | 0.5° | Faces tilted at most this much from horizontal count as flat. Up to 10°. |
| **Surface resolution** | 0 (from the tool) | See [above](#settings-shared-by-several-operations). |
| **Entry** | **Ramp along path** | **Ramp along path**, **Helix (circular)** or **Plunge**. Plunge needs a centre-cutting tool or a pre-drilled hole. |
| **Ramp angle** | The preset's ramp angle, else 2° | Shown with Ramp and Helix. |
| **Direction** | **Climb** | **Climb** or **Conventional**. |
| **Machine over openings** | Off | Cuts across holes, slots and pockets in a flat as if the flat went on over them. |
| **Longest empty travel** | 12.7 mm | Shown with **Machine over openings**: the widest opening crossed, measured as the largest circle that fits in it. Wider ones, such as a large bore, are gone around. |
| **Rest machining** | Off | Finishes only the flats where earlier operations left stock. See [Rest machining](#rest-machining). |
| **Smoothing (arcs)** | On | With **Smoothing tolerance**, 0.005 mm. |

The **Entry gap** and **Collisions** are on the **Heights** tab.

The operation warns when it finds *no flat areas between the top and bottom heights* or *no flat
area the tool can reach*, and when it leaves flats that are too small for the tool.

After roughing with 0.3 mm axial stock to leave, a flat area pass with the same 10 mm end mill
takes the floors to size while a ball end mill does the walls. Turn on **Machine over openings**
on a face with a row of 6 mm holes so the tool runs straight across them and does not circle
each one.

## 3D steep and shallow finishing

Finishes the whole surface in one operation: constant-height passes on areas steeper than
**Steep from**, parallel passes on the shallower ones, with a band both cover so no line is left
between them.

Use a ball or bull-nose end mill.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Steep from** | 40° | Surfaces steeper than this (from horizontal) get constant-height passes, shallower ones parallel passes. From 5° to 85°. |
| **Overlap** | 0.5 mm | Width of the band, about the line where the slope crosses the threshold, that both kinds of passes cover. |
| **Steep scallop height** | 0 | Spaces the constant-height passes by the wall's slope to leave this cusp. 0: the preset's ap apart. |
| **Shallow scallop height** | 0 | Sets the stepover of the parallel passes. 0: the preset's ae. |
| **Pass angle** | 0° | Direction of the parallel passes, measured from the X axis. |
| **Pattern** | **Zig-zag** | **Zig-zag** cuts both ways. **One way** cuts every parallel pass in the same direction and returns above the part. |
| **Sample spacing** | 0 (from the tool) | Spacing of the points along each parallel pass. |
| **Direction** | **Climb** | **Climb** or **Conventional**. |
| **Order** | **Steep areas first** | **Steep areas first** or **Shallow areas first**. |
| **Stock to leave** | 0 mm | Material left on the surface. Negative, down to -1 mm, cuts below it. |
| **Surface resolution** | 0 (from the tool) | See [above](#settings-shared-by-several-operations). |
| **Rest machining** | Off | See [Rest machining](#rest-machining). |
| **Horizontal lead-in radius**, **Vertical lead-in radius**, **Horizontal lead-out radius**, **Vertical lead-out radius** | Half the tool diameter | See [Leads on the finishing passes](#leads-on-the-finishing-passes). |
| **Smoothing (arcs)** | On | With **Smoothing tolerance**, 0.005 mm. |

With **Steep scallop height** at 0 and the preset's ap at 0, the operation has no toolpath: set one
of the two. With **Selected faces** as the boundary it finishes between those faces' heights.

## 3D pencil finishing

Single passes along the concave corners and fillets that a larger tool could not get into. A pass
runs wherever the reference tool (the larger tool that finished before) touched two faces at
once. Offset passes on each side widen the cleaned band.

Use a ball, bull-nose or flat end mill no larger than the reference tool. Other tools are
refused.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Reference tool diameter** | This operation's tool diameter | The larger tool that finished before. With this operation's own tool, the passes run in corners tighter than the tool. A reference smaller than the tool is refused. |
| **Corner angle** | 20° | Least angle between the two faces the reference tool touches for a corner to get a pass. From 1° to 170°. |
| **Offset passes each side** | 0 | Extra passes beside the pencil pass, a stepover apart along the surface, out to where the reference tool touched. None go up walls steeper than 80°. Up to 50. |
| **Scallop height** | 0 | Shown with offset passes. Sets their stepover, for a ball or bull-nose tool only. 0: the preset's ae. |
| **Stock to leave** | 0 mm | Material left on the surface. Negative, down to -1 mm, cuts below it. |
| **Surface resolution** | 0 (from the tool) | See [above](#settings-shared-by-several-operations). |
| **Rest machining** | Off | See [Rest machining](#rest-machining). |
| **Vertical lead-in radius**, **Horizontal lead-out radius**, **Vertical lead-out radius** | Half the tool diameter | See [Leads on the finishing passes](#leads-on-the-finishing-passes). |
| **Smoothing (arcs)** | On | With **Smoothing tolerance**, 0.005 mm. |

Offset passes with a flat end mill need the preset's ae: a scallop height cannot set their
stepover without a corner radius.

After finishing with a 6 mm ball, a 3 mm ball with **Reference tool diameter** 6 mm and two offset
passes each side cleans the 2 mm fillets the 6 mm left thick.

## 3D edge break

Breaks the edges you pick with a small chamfer or round, on flat, sloped and curved faces alike,
with the tool axis vertical. The break's width is held along each edge. Edges the tool cannot
reach without cutting into the part are skipped and listed in the operation's warnings.

Pick the edges in the **Edges** list on the **Geometry** tab, one click per edge. Use a chamfer
mill, an engraver or spot drill with a point angle, or a ball end mill. Other tools are refused.
Edge break needs a milling machine: it is refused in a lathe setup.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Width** | 0.3 mm | Width of the break from one face to the other, held along the edge. From 0.01 to 20 mm. |
| **Tip below the edge** | 0.3 mm | Chamfer mills: how far the tip goes below the break's lower edge, so the flank cuts the break and the tip stays clear. |
| **Lead line length** | A quarter of the tool diameter | Horizontal lead onto and off each edge, away from the part, where the tool is clear along it. Elsewhere the tool comes straight down. |
| **Gouge tolerance** | 0.01 mm | How far the tool may reach into the part beyond the break before an edge is skipped. |
| **Sample spacing** | 0.5 mm | Largest distance between the points along each edge. From 0.01 to 10 mm. |

Edge break has no machining boundary, rest machining or smoothing. **Collisions** is on its
**Heights** tab. Use it on edges a 2D chamfer cannot follow, such as the rim of a pocket whose
top face is curved.
