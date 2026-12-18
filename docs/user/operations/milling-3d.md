# 3D milling

The 3D operations machine the setup's part as a surface: moulds, fillets, drafted walls, sculpted
tops. Add them from **Setup > Add Operation > 3D**. Each one cuts with the tool along the
setup's WCS Z axis.

A typical job on an aluminium mould half:

1. **3D roughing** with a 10 mm 3-flute end mill, leaving 0.3 mm.
2. **3D roughing** again with a 6 mm end mill and **Rest machining** on, for the corners the 10 mm
   could not reach.
3. **3D flat area finishing** with the 10 mm end mill, for the floors and ledges.
4. **3D steep and shallow finishing** with a 6 mm ball end mill, for the rest of the surface.
5. **3D pencil finishing** with a 3 mm ball end mill, **Reference tool diameter** 6 mm, for the
   fillets the 6 mm ball could not get into.

The tabs every operation has (**Cutting**, **Geometry**, **Heights**, **Settings**) are described in
[Operations](../operations.md).

## Step down and stepover come from the preset

The 3D operations have no step down or stepover of their own. They take the cutting preset's
**Axial depth (ap)** as the step down and its **Radial depth (ae)** as the stepover, and you can
change both for one operation on its **Cutting** tab. An operation that needs one of them and finds
it at 0 refuses to generate and says which.

The finishing operations can set the stepover from a **Scallop height** instead: leave it at 0 to
use ae, or set it (0.005 mm, say) to have the stepover worked out from the tool's shape.

## Machining boundary

On the **Geometry** tab, **Machining boundary** limits where the tool may go, seen from above. It
is **None** on a new operation: the operation machines the whole part.

| Machining boundary | Where the tool may go |
| --- | --- |
| **None** | Everywhere. |
| **Selected faces** | The outline of the faces you pick on this tab. With none picked: everywhere. |
| **Selected contours** | Inside closed chains of edges, or faces by their outer outline, on the part or a fixture. One click on an edge takes its whole outline. |
| **Sketch** | Inside the closed profiles of a sketch you choose in the **Sketch** field. **New Sketch** in the **Setup** menu draws one. |
| **Part silhouette** | The part's outline seen from above. |
| **Part bounding box** | The rectangle around the part. |
| **Stock bounding box** | The rectangle around the stock. |

With any boundary but **None**, three more fields appear:

- **Machine**: **Inside the boundary** (the default) or **Outside the boundary**, to keep the tool
  out of an area and machine everything else.
- **Tool containment**: **Tool inside** keeps the whole tool on the machined side,
  **Tool centre on the boundary** puts its centre on it, **Tool outside** (the default) lets its
  edge reach just past it so the whole boundary area gets cut.
- **Boundary offset**: moves the boundary out (positive) or in (negative) before the tool
  containment is applied.

With **Selected faces**, contour, waterline and steep and shallow finishing also cut only between
the highest and lowest points of those faces, unless the **Top** and **Bottom** heights on the **Heights** tab say
otherwise. Pick the fillet faces around a boss and a waterline pass finishes only that band.

## Rest machining

3D roughing and the finishing operations other than waterline finishing have a **Rest machining**
checkbox.
With it on, the operation simulates the setup's earlier operations and cuts only where they left
material. Two fields come with it:

| Parameter | Default | What it does |
| --- | --- | --- |
| **Rest detection resolution** | 0 (from the stock size) | Spacing of the simulated stock used to find the rest. Smaller finds thinner rest and takes longer. |
| **Ignore rest thinner than** | 0.05 mm | Rest thinner than this is left alone, so the tool does not chase slivers. |

The rest is what the earlier operations really left, allowance included. A rest roughing pass
with a 6 mm end mill after a 10 mm one with the same **Radial stock to leave** cuts the corners
and the stairs, and leaves the walls alone.

## Settings shared by several operations

**Surface resolution** is the spacing of the height map the passes are worked out on. 0 takes it
from the tool size. Set it smaller (0.05 mm) when a small detail such as an engraved letter or a
0.5 mm fillet comes out soft, and expect generation to take longer.

**Sample spacing** (parallel and steep and shallow finishing) is the spacing of the points along
each pass, 0 from the tool size.

**Stock to leave** on a finishing operation goes all round the surface. It can be negative, down
to -1 mm, to cut below the model: an EDM electrode's spark gap, for example.

**Direction** is **Climb** (the default) or **Conventional**.

**Smoothing (arcs)**, on by default, writes G2/G3 arcs and long lines in place of runs of short
moves, within **Smoothing tolerance** (0.005 mm). Turn it off for a control that has no arc
moves.

**Entry gap** (3D roughing and flat area finishing, on the **Heights** tab, default 1 mm) is how
far above the material each ramp, helix or plunge starts.

**Collisions** on the **Heights** tab checks the tool, shank and holder against the fixtures,
workholding and part. See [Operations](../operations.md).

### Leads on the finishing passes

Parallel, waterline, contour, pencil and steep and shallow finishing have leads, each taken from
the tool while you leave it unset:

| Parameter | While unset | What it does |
| --- | --- | --- |
| **Horizontal lead-in radius** | Half the tool diameter | Arc onto each constant-height loop from the air beside it. Not on parallel and pencil finishing. |
| **Vertical lead-in radius** | Half the tool diameter | Arc in the vertical plane that sweeps the tool down onto the start of the cut, so it does not plunge there. 0: straight down. |
| **Horizontal lead-out radius** | Half the tool diameter | Arc that turns the tool sideways off the end of a pass. 0: none. |
| **Vertical lead-out radius** | Half the tool diameter | Arc that lifts the tool off the end of the cut, so it leaves no mark. 0: straight up. |

## 3D roughing

Removes the bulk of the material around the part, level by level from the top down, and leaves an
even allowance for finishing. Each level is cleared by following the remaining material with the
tool's engagement held at that of a straight cut one stepover wide, so a 10 mm end mill at 1 mm ae
never takes a full-width slot in a corner. The step down is the preset's ap.

The levels go from the **Top** height (the stock's top unless you set it) down to the **Bottom**
height (the part's lowest point or the stock's bottom, whichever is higher).

Use an end mill (flat or bull-nose). Give the stock its real shape: roughing works from the stock
outline.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Radial stock to leave** | 0.3 mm | Material left on the walls. |
| **Axial stock to leave** | 0.3 mm | Material left on the floors. |
| **Surface resolution** | 0 (from the tool) | See above. |
| **Entry** | **Helix (circular)** | **Helix (circular)**, **Ramp along path** or **Plunge**. Plunge needs a centre-cutting tool or a pre-drilled hole. |
| **Ramp angle** | The preset's ramp angle | Angle of the ramp or helix. Shown with Helix and Ramp. |
| **Helix radius** | 80% of the tool radius | Shown with Helix. |
| **Smallest helix radius** | 30% of the tool radius | Where the helix or ramp does not fit a closed area, it shrinks down to this radius. An area too small for it is left uncut. Shown with Helix and Ramp. |
| **Direction** | **Climb** | |
| **Lead radius** | 1.27 mm | Arcs into and out of each cut, tangent to it. Smaller where this size does not fit. 0: none. |
| **Largest engagement angle** | 0 (from the stepover) | The most of the tool's edge in the material at any point. 0 holds it to the angle of a straight cut one stepover wide. A set angle replaces that; the feeds stay as set. |
| **Pass along walls** | On | A last pass along the walls at the radial stock to leave, taking what the clearing left on them. Off is faster; what stays on the walls is reported as left material. |
| **Ignore pieces smaller than** | 0.3 mm² | Pieces of material smaller than this are left, not entered. Larger means fewer lifts; smaller leaves less for the finishing tool. |
| **Maximum stay-down distance** | 20 mm | Longest link at depth, at the cutting feed, from one cut to the next. A longer one lifts, and so does any link that would cut material. 0: always lift. |
| **Retract type** | **Minimum** | **Minimum** lifts the lowest that is safe. **Full (retract height)** always goes over the retract height. |
| **Fine step down** | 1.25 mm | Extra levels this far apart between the step-down levels, cutting only next to sloped and rounded walls, so the stairs left on fillets, chamfers and drafts are at most about this tall. 0: none. |
| **Order** | **Level by level** | **Area by area** cuts each pocket through all its levels before moving to the next. |
| **Extra levels at flat areas** | On | Where a flat lies between two step-down levels, adds a partial level at its height plus the axial stock to leave, so every flat keeps only the allowance. |

Rest machining, the machining boundary, smoothing and the entry gap are described above.

A 4 mm step down with a 10 mm end mill leaves 4 mm stairs on a drafted wall. The fine step down
cuts those to 1.25 mm, so the finishing tool meets an even load. Raise it to 2 mm on a part with
few sloped walls to save time.

## 3D parallel finishing

Parallel passes across the part, each following the surface. Best on shallow and gently curved
areas. On steep walls the passes spread apart and leave wide scallops: finish those with
waterline or contour finishing.

Use a ball or bull-nose end mill.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Scallop height** | 0 | Sets the stepover. 0: the preset's ae. |
| **Pass angle** | 0° | Direction of the passes from the X axis. |
| **Sample spacing** | 0 (from the tool) | See above. |
| **Stock to leave** | 0 mm | Negative cuts below the surface. |
| **Pattern** | **Zig-zag** | **Zig-zag** cuts both ways. **One way** cuts every pass the same way and returns above the part. |

Rest machining, leads (vertical lead-in, horizontal and vertical lead-out), boundary and smoothing
as above.

A 6 mm ball at a 0.005 mm scallop height steps over about 0.35 mm. Run the passes at 45° to a
part's main features so no pass runs exactly along a wall.

## 3D contour finishing

Passes around the part at constant heights, for steep walls and blends. The step between levels
follows the slope: steep walls get large steps, fillets and curved blends as many as the scallop
height needs. Walls shallower than **Shallowest wall** are left for flat or parallel finishing.

Use a ball or bull-nose end mill.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Scallop height** | 0.01 mm | The cusp left between passes; it sets the step down from the wall's slope. |
| **Max step down** | 0 | Caps the step on steep walls. 0: as the scallop height allows. |
| **Shallowest wall** | 5° | Walls shallower than this do not set the step. |
| **Stock to leave** | 0 mm | |
| **Surface resolution** | 0 (from the tool) | |
| **Direction** | **Climb** | |

Rest machining, leads, boundary and smoothing as above. With a 6 mm ball the default 0.01 mm
scallop height puts the levels about 0.5 mm apart on a vertical wall, closer where the wall
leans back.

## 3D waterline finishing

Passes around the part at constant Z levels, the preset's ap apart. Simpler than contour
finishing: the levels do not follow the slope, so use it on walls that are close to vertical.

Use a ball or bull-nose end mill.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Stock to leave** | 0 mm | |
| **Surface resolution** | 0 (from the tool) | |
| **Direction** | **Climb** | |

Leads, boundary and smoothing as above. Waterline finishing has no rest machining.

## 3D flat area finishing

Finishes only the flat areas (floors, ledges, tops) to their exact heights, and leaves the walls
alone. Each flat gets contour-parallel loops at its own height. Flats open to the side of the
stock are entered from outside it; the others by the **Entry** you choose.

Use a tool with a flat bottom: a flat or bull-nose end mill. Any other tool is refused.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Radial stock to leave** | 0 mm | On the walls next to the flats. |
| **Axial stock to leave** | 0 mm | On the flats. |
| **Flat within** | 0.5° | Faces tilted at most this much from horizontal count as flat. |
| **Surface resolution** | 0 (from the tool) | |
| **Entry** | **Ramp along path** | **Ramp along path**, **Helix (circular)** or **Plunge**. |
| **Ramp angle** | The preset's ramp angle | Shown with Ramp and Helix. |
| **Direction** | **Climb** | |
| **Machine over openings** | Off | Cuts across holes, slots and pockets in a flat as if the flat went on over them. |
| **Max empty travel** | 12.7 mm | With the above: the widest opening crossed (the largest circle that fits in it). Wider ones are gone around. |

Rest machining, boundary, smoothing and the entry gap as above. With **Selected faces** as the
boundary, only the flats among those faces are finished.

After roughing with 0.3 mm axial stock to leave, a flat area pass with the same 10 mm end mill
takes the floors to size while a ball end mill does the walls. Turn on **Machine over openings**
on a face with a row of 6 mm holes so the tool runs straight across them instead of circling each.

## 3D steep and shallow finishing

Finishes the whole surface in one operation: constant-height passes on areas steeper than
**Steep from**, parallel passes on the shallower ones, with a band both cover so no line is left
between them.

Use a ball or bull-nose end mill.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Steep from** | 40° | Surfaces steeper than this (from horizontal) get constant-height passes. |
| **Overlap** | 0.5 mm | Width of the band about the threshold line that both kinds of passes cover. |
| **Steep cusp height** | 0 | Spaces the constant-height passes by the wall's slope to leave this cusp. 0: the preset's ap apart. |
| **Shallow scallop height** | 0 | Sets the stepover of the parallel passes. 0: the preset's ae. |
| **Pass angle** | 0° | Direction of the parallel passes from the X axis. |
| **Pattern** | **Zig-zag** | **Zig-zag** or **One way**. |
| **Sample spacing** | 0 (from the tool) | |
| **Direction** | **Climb** | |
| **Order** | **Steep areas first** | Or **Shallow areas first**. |
| **Stock to leave** | 0 mm | |
| **Surface resolution** | 0 (from the tool) | |

Rest machining, leads, boundary and smoothing as above. With **Selected faces** as the boundary
it finishes between those faces' heights.

## 3D pencil finishing

Single passes along the concave corners and fillets that a larger tool could not get into. A pass
runs wherever the **reference tool** (the larger tool that finished before) touched two faces at
once. Offset passes on each side widen the cleaned band.

Use a ball, bull-nose or flat end mill no larger than the reference tool.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Reference tool diameter** | This operation's tool diameter | The larger tool that finished before. It cannot be smaller than this operation's tool. |
| **Corner angle** | 20° | Least angle between the two faces the reference tool touches for a corner to get a pass. |
| **Offset passes each side** | 0 | Extra passes beside the pencil pass, a stepover apart along the surface, out to where the reference tool touched. None go up walls steeper than 80°. |
| **Scallop height** | 0 | Shown with offset passes. Sets their stepover (ball or bull-nose tools only). 0: the preset's ae. |
| **Stock to leave** | 0 mm | |
| **Surface resolution** | 0 (from the tool) | |

Rest machining, leads (vertical lead-in, horizontal and vertical lead-out), boundary and smoothing
as above.

After finishing with a 6 mm ball, a 3 mm ball with **Reference tool diameter** 6 mm and two offset
passes each side cleans the 2 mm fillets the 6 mm left thick.

## 3D edge break

Breaks the edges you pick with a small chamfer or round, on flat, sloped and curved faces alike,
with the tool axis vertical. The break's width is held along each edge. Edges the tool cannot
reach without cutting into the part are skipped and listed in the operation's warnings.

Pick the edges on the **Geometry** tab, one click per edge. Use a chamfer mill, an engraver or
spot drill with a point angle, or a ball end mill.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Width** | 0.3 mm | Width of the break from one face to the other. |
| **Tip below the edge** | 0.3 mm | Chamfer mills: how far the tip goes below the break's lower edge, so the flank cuts it and not the tip. |
| **Lead line length** | A quarter of the tool diameter | Horizontal lead onto and off each edge, away from the part, where the tool is clear. Else it comes straight down. |
| **Gouge tolerance** | 0.01 mm | How far the tool may reach into the part beyond the break before an edge is skipped. |
| **Point spacing** | 0.5 mm | Largest distance between the points along each edge. |

Edge break has no machining boundary, rest machining or smoothing. Use it on edges a 2D chamfer
cannot follow, such as the rim of a pocket whose top face is curved.
