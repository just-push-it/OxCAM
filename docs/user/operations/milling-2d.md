# 2D milling

The **Setup > Add Operation > 2D** operations cut from above with the tool axis along the
setup's Z (or the operation's own axis, on the [Orientation](../operations.md#orientation) tab):
faces, pockets, walls, chamfers, engraving, and holes milled on a helix.

The tabs they share (Cutting, Geometry, Heights) are on [Operations](../operations.md). This
page gives each operation's own parameters, on its Settings tab unless the table says
otherwise. Lengths are in mm; an inch project shows them in inches. A default "from the tool"
follows the tool's diameter (D) while you leave the field unset.

The stepover of every 2D operation is the cutting preset's **Radial depth (ae)**, and the step
down its **Axial depth (ap)**, both changeable on the Cutting tab. An operation with
**Multiple step downs** cuts its whole depth in one pass while that is off; on, it shows a
**Step down** field under it, which starts at the preset's ap.

On a lathe with a live tool, these operations also show **Live tool axes**. **C and X: polar
interpolation**, the default, works on the part's face on any machine with a C axis. **Y axis:
C held still** moves X, Y and Z on the face or across the part, and shows **C held at**
(default 0°): the C position while the tool works on the face. See [Turning](turning.md).

Every operation on this page has the **Collisions** settings on its Heights tab
([Heights](../operations.md#heights)).

## Facing

Flattens the top of the stock with parallel passes across the whole stock outline, down to the
top of the part. It selects no geometry. It needs the setup's model, to know where the part's
top is.

| Parameter | Default | What it does |
|---|---|---|
| **Stock to leave** | 0 | Material left on the faced surface for a finish pass. |
| **Multiple step downs** | Off | Off: one pass at the full depth. On: levels a **Step down** apart. |
| **Pass angle** | 0° | Direction of the passes, from the X axis. |
| **Pattern** | Zig-zag | **Zig-zag** cuts both ways. **One way** cuts every pass in the same direction and returns above the part. |
| **Overrun past edge** | 2 | How far the tool's edge travels past the stock outline. |

Top defaults to the top of the stock, Bottom to the top of the part. To take 1.5 mm off the top
of a saw-cut blank, leave the Bottom at **Top of part** and turn on **Multiple step downs** with
a 0.5 mm step down: three passes. A 50 mm face mill with a 35 mm ae steps over 70% of its
diameter.

## 2D pocket

Clears the material inside the selected floor faces, level by level, with offset passes from
the inside out that keep the tool's load even. Select the pocket's floor on the Geometry tab.
Top defaults to the top of the stock, Bottom to the floor you selected.

A pocket can run out of the part: a channel, a step, a pocket at a corner. OxCAM sees from the model
which sides have no wall. There the tool cuts straight out to the edge of the stock, no wider than
the opening, so nothing is left across it. It also comes in there: down beside the stock at the
plunge feed, then in at the cutting feed. If something is in the way outside, such as a jaw, it uses
the **Entry** set.

Only the faces you select are cut. Where a face you did not select lies beside the floor, at the same
height or lower, the tool goes over it just far enough to finish the selected floor: half its diameter,
or a little more in a sharp corner or a narrow strip. Select that face too to cut both. A face narrower
than the tool's radius, such as a chamfer along the part's side, does not stop it.

Walls with a radius or chamfer at the foot are cut up to the wall at every level, as far as the tool
goes without cutting into the radius. The last level stops short of the wall there, so it leaves a
ledge as tall as the step down, or as the pocket with **Multiple step downs** off. **Fine step down**
takes it off: after the last level the tool works back up the radius in steps of that size, each one
closer to the wall, until it reaches the wall. Only small stairs stay in the radius. A bull nose with
a corner no larger than the radius follows it at the floor and needs no steps.

With a bull nose, the two passes in the middle of a pocket can end up further apart than the flat of
the tool. OxCAM adds a pass there on the floor, so no ridge is left. A ball end mill leaves ridges
between all its passes: bring them down with a smaller stepover.

Select several floors to cut several pockets in one operation. With **Bottom** at **Selected
geometry** each is cut to its own floor; any other Bottom cuts them all to that height. With
**Order** at **By pocket** one pocket is finished before the next. **By level** cuts all of them at
one height before going lower, which suits thin walls between pockets. In a stepped pocket, select
every step: the whole opening is cleared down to the highest one, and the deeper ones go on from
there. Step downs are spread over each depth, and the axial stock to leave stays on every floor. A
pocket the tool does not fit in is left out, with a warning that gives its floor's Z.

A pocket wide enough for the tool but too small for the **Entry** is left uncut too, with a warning
that gives its floor's Z: use a smaller **Helix radius** or **Smallest helix radius**, or another
entry.

With floors at different heights, Bottom at **Selected geometry** is each pocket's own floor, and
its offset moves every floor by the same amount (-0.1 mm: each pocket 0.1 mm deeper). The Heights
tab shows the lowest. Any other Bottom is one height that all the selected pockets are cut to.

A floor that faces away from the tool (a face looking down, or a 4th-axis Tool orientation of the
wrong sign) is refused, and the message gives the Tool orientation that faces it, such as *use
Tilt 180°*. Plunge roughing refuses it the same way.

| Parameter | Default | What it does |
|---|---|---|
| **Radial stock to leave** | 0.3 | Left on the walls for a finish pass. |
| **Axial stock to leave** | 0.3 | Left on the floor. |
| **Multiple step downs** | Off | Levels a **Step down** apart. |
| **Order** | By pocket | Finish one pocket before the next, or cut every pocket level by level. |
| **Stay down between levels** | Off | Go to the next level without retracting, where the way there is already cut. Shown with multiple step downs. |
| **Fine step down** | 0 (none) | Size of the steps back up a radius or chamfer at the foot of the walls. |
| **Entry** | Helix (circular) | Helix, ramp along the path, or plunge. |
| **Ramp angle** | Preset's, else 2° | Angle of the helix or ramp. Shown with a helix or ramp entry. |
| **Helix radius** | 0.8 × tool radius | Radius of the helical entry. Shown with a helix entry. |
| **Smallest helix radius** | 0.8 × tool radius | Where the helix does not fit, it shrinks down to this. Shown with a helix entry. |
| **Direction** | Climb | Climb or conventional. |
| **Rest machining** | Off | Cut only the material the setup's earlier operations left, found on the simulated stock. |
| **Rest detection resolution** | 0 (from the stock size) | Shown with rest machining. Smaller finds thinner rest and takes longer. |
| **Thinnest rest** | 0.02 | Shown with rest machining. |
| **Smoothing (arcs)** | On | Arcs and long lines within the **Smoothing tolerance** (0.005). |

On the Heights tab, **Entry gap** (1 mm) is how far above the material each helix or ramp
starts.

A typical aluminium pocket with a 10 mm 3-flute end mill: ae 4 mm, ap 5 mm with **Multiple step
downs** on, helix entry at 2°, 0.3 mm radial stock to leave for a 2D contour to finish the walls.
**Rest machining** after a larger tool cleans only the corners it could not reach: rough with a
12 mm tool, then pocket the same floor with a 6 mm tool and rest machining on.

## 2D contour

Cuts along the outline of the selected faces or edges: profiles, walls and cut-outs. A picked
floor gives the walls that rise from it, bosses included; where the floor is open at the side of the
part, nothing is cut. Floor faces that touch count as one floor. A face with no wall rising from it
(the bottom of the part, the top of a boss) is cut around the outside. A picked wall gives the edge along its foot, at the wall's bottom, as
if you had picked that edge: pocket walls are cut from inside, outside walls from outside, and
walls that meet make one contour. A face that is neither flat nor a wall (a draft or a fillet)
is refused; pick the floor, the walls or the edges along the foot instead. Each
closed outline is cut on its side away from the part, also with another outline around it: a bore picked
with the pocket it is in is cut from inside. The gear button on its row reverses it. A floor with its
side reversed there is cut along its whole outline, on that side.
Open contours (picked in **Open** mode) run on their left or right, with an extension past each
end. **Start point** on the Geometry tab sets where the lead-in goes in. On **Automatic** a closed
outline starts where its leads fit at the size set, clear of the rest of the part. Top defaults to the top
of the part, Bottom to the selected faces or edges.

With walls, edges or floors at different heights, Bottom at **Selected geometry** is each one's own
bottom, and its offset moves them all by the same amount. The Heights tab shows the lowest. Any other
Bottom is one height that everything selected is cut to. Top is the same for all of them: step downs go
from it to each bottom, and holding tabs are measured up from each bottom.

| Parameter | Default | What it does |
|---|---|---|
| **Radial stock to leave** | 0 | Left on the wall. Negative cuts past the outline (down to -10). |
| **Axial stock to leave** | 0 | Left on the floor. |
| **Multiple step downs** | Off | Levels a **Step down** apart. |
| **Radial passes** | 1 | Side-by-side passes that step in to the final wall. |
| **Pass spacing** | 0.5 | Shown with more than one pass. |
| **Spring pass** | Off | Repeats the final pass at full depth, for what deflection left. |
| **Lead radius** | 0.5 × D | Arcs on to and off the wall. 0: straight on. With **In control**: 0.55 × D, and always more than the tool's radius. |
| **Lead line length** | 0 | Straight approach before the lead arc. With **In control**: 0.55 × D. |
| **Vertical lead-in radius** | 0.5 × D | Arc in the vertical plane down on to the cut, or on to the lead line. |
| **Vertical lead-out radius** | 0.5 × D | Arc that lifts the tool off the end of the cut, or of the lead line. |
| **Direction** | Climb | Climb or conventional. |
| **Compensation** | In computer | Who keeps the tool its radius off the wall, and whether you can adjust for wear at the machine: **In computer**, **Wear**, **Inverse wear** or **In control (G41/G42)**. See [below](#cutter-compensation). |
| **Holding tabs** | Off | Bridges left uncut along each closed outline, so the part stays attached to the stock. The tool goes over them at the cut feed, and straight down beside a square one at the plunge feed. The tab rows below show with it on. |
| **Tab placement** | By count | **By count** puts the same number of tabs on every outline. **By spacing** shares each outline's length out evenly. |
| **Tabs per outline** | 4 | With placement by count. Spread evenly, moved off corners and short segments where they can be. |
| **Tab spacing** | 100 | With placement by spacing: about one tab per this length of outline, and at least one on each. |
| **Tab width** | 5 | Along the outline, at its narrowest. The tool stays up over this width plus its diameter. |
| **Tab height** | 2 | Above the contour's bottom. Only the passes below their top go over them. |
| **Tab shape** | Square | **Square**: step up and over. **Triangular**: ramp up and over, leaving a triangle that breaks off with less force. |
| **Smoothing (arcs)** | On | Arcs and long lines within the **Smoothing tolerance** (0.005). |

On the Heights tab, **Entry gap** (1 mm) is how far above the material the tool starts to feed
down on to each level's start.

Finishing a wall after the pocket above: one pass, 0 stock to leave, ap the full wall height,
**Spring pass** on for a tall thin wall. Cutting a part out of plate: Bottom at **Bottom of
part** with a -0.5 mm offset to cut through, and four 5 mm × 1.5 mm tabs; break them off and
deburr by hand.

A lead that would gouge the part, the outline followed or anything else beside it, is halved until it
fits, or left out if none does. That happens where you picked the start point, on an open contour, and
where the leads fit nowhere along the outline. A warning says
so in both cases.

Tabs go on closed outlines only: an open contour gets none, with a warning. Tabs as high as
the contour's top leave nothing cut where they are, and tabs that cover a whole outline leave it
uncut below their top: a warning says so in both cases.

### Cutter compensation

| Choice | The program | What goes in D on the control |
|---|---|---|
| **In computer** | The tool's centre, without G41/G42. | Nothing: the program does not use it. |
| **Wear** | The tool's centre, with G41 or G42. | Only the wear: 0 for a tool that cuts to size, negative for one that is undersize (it moves closer to the wall). |
| **Inverse wear** | The same as **Wear**, with G41 and G42 swapped. | Only the wear, with the opposite sign: positive for an undersize tool. |
| **In control (G41/G42)** | The wall itself, with G41 or G42. | The tool: its radius or diameter, whichever your control takes, with its wear. |

The setup's post writes G41 or G42 with the tool's D, and G40 on the way out. Climb and conventional,
inside and outside each get the side that keeps the tool off the wall.

!!! warning
    Set D to suit the choice before the first cut. The tool's whole size in D with **Wear**
    leaves the wall uncut by the tool's radius, and with **Inverse wear** it cuts into the wall by
    it, as an empty D with **In control** does.

**Wear**, **Inverse wear** and **In control** need a **Lead line length**. The tool comes down the
vertical lead-in arc, and G41 or G42 comes on along the straight line after it, before the lead arc. G40
is on the straight line out, before the tool goes up the vertical lead-out arc. For **In control** the
line has to be longer than the tool's radius: the field starts at 1.1 × the radius.

With **In control** the tool starts on the programmed line and moves over by its radius along it. Where
that would cut an island or another wall, the line is halved until the tool is clear, but not below 1.1 ×
the tool's radius. The operation warns "lead-in line shortened to 4 mm where it would gouge the part", or
the same for the lead-out line. Where even the shortest line would cut the part, the operation is refused:
choose another start point or a smaller tool.

With a Lead line length of 0 there is no straight line to turn the compensation on or off along. **In
control** then cuts into the wall, with the warning "Lead line length is 0: In control cuts into the wall
where the compensation comes on". For all three:

- The vertical lead arcs are left out, with the warning "vertical leads need a Lead line length",
  and G40 goes with the retract.
- The compensation comes on along the first straight move of the cut, on the wall itself.
- Posting warns "cutter compensation must start on a straight move; add a lead-in line" when an arc,
  such as the lead arc, comes before that move. It does not when the cut starts on a straight wall
  without a lead arc.

With a **Lead radius** of 0, **Wear** and **Inverse wear** run the line square on to the wall and off
it. **In control** needs a lead arc larger than the tool's radius: the field starts at 1.1 × the radius,
and a value that is not larger than the radius is refused with a message.

With **In control** the offset comes off along the lead-out line, so the tool moves sideways by its radius
there. Where that would cut an island or another wall, but the line itself is clear with the compensation
on, G40 stays on the retract, there is no vertical lead-out arc, and the operation warns "compensation goes off on the retract, with no vertical lead-out,
where the lead-out line would gouge the part". The MASSO post refuses such a contour, because a MASSO
needs a straight line to turn the compensation off along: use a shorter Lead line length or another
start point.

An **In control** contour saved without a Lead line length gets the 1.1 × radius line once you regenerate
its toolpath. One saved with 0 in the field keeps the 0.

A contour saved with one of these three choices before OxCAM 0.6 gets no vertical arcs: both radii open
at 0. G40 moves to its lead-out line. With **Wear** or **Inverse wear** and Lead radius 0, it also gets
its lead line once you regenerate the toolpath. A Lead radius that **In control** made larger without
saying so opens as the one it used. A formula there stays as you wrote it.

One D holds one value. Contours that need different values in it, such as **Wear** and **In control**,
need the tool under separate tool numbers. Posting warns when they share one, and still writes the
program.

A MASSO control takes no D and uses the diameter in its tool table: with **Wear** that diameter has
to hold only the wear, not the tool.

[The simulation](../simulation.md) cuts **Wear** and **Inverse wear** with no wear, and
**In control** with the diameter entered for the tool.

## Chamfer

Breaks the selected edges with a pointed tool running along the outline: chamfer mill,
engraver, spot drill, drill or centre drill, with its point angle set in the tool library. The
chamfer's angle is the tool's. Select horizontal edges on the Geometry tab; each outline is cut
on its side away from the part unless you reverse it. Open contours work as on a 2D contour.

| Parameter | Default | What it does |
|---|---|---|
| **Width** | 0.5 | Horizontal width of the chamfer. |
| **Tip below the edge** | 0.5 | How far the tip goes below the chamfer's lower edge, so the flank cuts and not the fragile tip. |
| **Lead radius** | 0.25 × D | Arcs on to and off the edge. |
| **Vertical lead-in radius** | 0.5 × D | Arc down on to the cut. |
| **Vertical lead-out radius** | 0.5 × D | Arc off the end of the cut. |
| **Direction** | Climb | Climb or conventional. |
| **Smoothing (arcs)** | On | Arcs and long lines within the **Smoothing tolerance** (0.005). |

The depth comes from the width and the tool's angle: a chamfer has no Top or Bottom height.
On the Heights tab, **Entry gap** (1 mm) is how far above the material the tool starts to feed
down on to the cut. Edges at different heights are cut highest first. A chamfer wider than the
tool's cone can cut is refused, with the sizes in the message.

A 0.5 mm × 45° break on 6061 with a 90° 6 mm chamfer mill: width 0.5, tip 0.5 mm below the
edge. On a thin top skin, lower the tip offset so the point does not reach the floor below.

A chamfer the model already has: select its **bottom edge** (where the chamfer meets the wall)
and set **Width** to 0. The tool follows that edge with its flank on it, the tip **Tip below the
edge** lower, and the flank cuts the modelled chamfer. Its size is the model's; nothing is read
from it, so the tool's angle must be the chamfer's.

## 2D trace

Runs the tool along the selected edges, open chains or closed, on them or beside them, to a
depth: engraving, scribing, part marking, and slots along a curve. Select the edges on the
Geometry tab; edges that meet run on as one chain. **Start point** sets where each chain starts.

| Parameter | Default | What it does |
|---|---|---|
| **Depth** | 0.2 | How deep the tip goes below the edges' lowest point, or below the surface when following it. 0: on them. |
| **Multiple step downs** | Off | Shown with a depth above 0. |
| **Tool position** | On the line | **On the line**, **Left of the line** or **Right of the line**, looking the way the tool travels. Left climbs with the spindle turning clockwise. A closed chain runs counter-clockwise, so Left is its inside. |
| **Distance from line** | 0 | Gap between the tool's side and the line, left or right. Negative takes the tool over it. |
| **Radial passes** | 1 | Left or right: passes from farther out, stepping in to the line, for a wider slot. |
| **Pass spacing** | 0.5 | Shown with more than one pass. |
| **Reverse** | Off | Runs each chain the other way. |
| **Entry** | Plunge | **Plunge** (a centre-cutting or pointed tool) or **Ramp along path**, back and forth on an open chain. |
| **Ramp angle** | Preset's, else 2° | Shown with a ramp entry. |
| **Follow the surface** | Off | Keeps the depth below the part's surface under the tool, for engraving curved and sloping faces. |
| **Sample spacing** | 0.5 | With surface following: spacing of the surface heights along the path. |
| **Smoothing (arcs)** | On | Arcs and long lines within the **Smoothing tolerance** (0.005). |

A trace has no Top or Bottom height: its depth is the **Depth**. On the Heights tab, **Entry
gap** (1 mm) is how far above the material each entry starts.

Engraving a part number with a 60° 0.2 mm-tip engraver: depth 0.1 mm, on the line, plunge
entry. For a 6 mm slot along a curve with a 4 mm end mill: **Left of the line**, 3 radial
passes 1 mm apart.

## Plunge roughing

Clears a pocket with overlapping straight plunges, row by row, then plunges along its wall. The
tool loads along its axis, where it is stiffest: use it for deep pockets and long tools, with a
plunge mill or a centre-cutting end mill. Select the floor faces on the Geometry tab. Top
defaults to the top of the stock, Bottom to the floor.

| Parameter | Default | What it does |
|---|---|---|
| **Plunge spacing** | 0.5 × D | Distance between plunges along a row. The rows are the preset's ae apart. |
| **Stagger rows** | On | Shifts every other row by half a spacing: fewer, smaller cusps. |
| **Plunge along the wall** | On | Finishes with plunges along the boundary. |
| **Radial stock to leave** | 0 | Left on the walls. |
| **Axial stock to leave** | 0 | Left on the floor. |

Every plunge goes to the full depth at the **Plunge feed rate**, and the tool hops just above
the stock top between plunges. A warning says when the spacing and ae leave material
between the plunges. Follow it with a 2D contour or a 2D pocket to clean up the scallops on the
walls.

## Bore

Mills the selected holes to size with an end mill on a helix, then a full circle at the bottom.
With a reamer or a boring bar as its tool, it bores in a cycle (feed in, feed out) as
Drilling's boring cycles do ([Holes](holes.md)). Select the holes on the Geometry tab
([Selecting the holes](holes.md#selecting-the-holes)).

| Parameter | Default | What it does |
|---|---|---|
| **Helix pitch** | 1 | End mills: depth per turn. |
| **Stock to leave** | 0 | Left on the bore wall for a finish pass. |
| **Breakthrough** | 0 | On the Heights tab. Extra depth past the bottom of through holes, while the Bottom is measured from each hole's bottom. |
| **Direction** | Climb | Climb goes counter-clockwise in a hole. |

The helix starts the **Entry gap** (1 mm, on the Heights tab) above each hole's top. A hole no
larger than the tool is skipped with a warning. An entry gap above the R plane is lowered to
it, with a warning. A reamer or a boring bar bores in a cycle and does not use the entry gap.

Bore has a **Top** height on the Heights tab: by default the highest of the selected holes. Its
**Feed (R plane)** is 2 mm above that Top height, so on a stepped hole (a counterbore and the
smaller hole under it, selected together) the tool rapids no lower than 2 mm above the top step
and feeds down from there into every step, whichever it bores first. Set Top to one height of
your own and it is used as set. A Bore saved by an earlier version keeps its Feed (R plane) at
each hole's top: choose **Top height** for it to feed from above the Top height.

The feed rate is the tool centre's on the helix, exactly as set: OxCAM does not compensate it
for the arc. In a 12 mm hole with an 8 mm end mill the cutting edge travels three times as far
as the centre, so set the feed rate with that in mind. Rough a 20 mm hole with a 10 mm end mill
and 0.2 mm stock to leave, then finish with a second Bore at 0.

## Thread milling

Mills threads with a thread mill on a helix at the thread's pitch: internal threads in the
selected holes, external ones around bosses and studs. The tool must be a thread mill. The
thread runs from each hole's top down to the Bottom height (by default each hole's bottom).

| Parameter | Default | What it does |
|---|---|---|
| **Side** | Internal: in holes | **Internal** threads in holes, **External** on bosses and studs. External picks bosses on the Geometry tab. |
| **Pitch** | 0 | 0: the pitch a multi-form thread mill is made for. A single-point thread mill needs it set, within the pitches the tool cuts. |
| **Major diameter** | 0 | 0: internal, the hole's diameter + 1.0825 × pitch (a tap drill hole); external, the boss's diameter. |
| **Thread depth (radial)** | 0 | Depth of the thread form. 0: 0.5413 × pitch internal, 0.6134 × pitch external. |
| **Hand** | Right hand | Right- or left-hand thread. |
| **Direction** | Climb | With the hand, sets which way the tool goes around and whether it climbs up or down. |
| **Tool form** | Single point: one turn per pitch | **Single point: one turn per pitch**: a turn for each pitch over the thread's length. **Multi-form: one turn for the whole length**: a multi-form mill cuts every thread at once. A single-point thread mill refuses Multi-form. |
| **Radial passes** | 1 | Equal steps into the thread depth, the last at full depth. |
| **Spring pass** | Off | Repeats the last pass at full depth. |
| **Lead radius** | 0.5 × D | External only: the arc on to the thread from outside the major diameter. Must be larger than the thread depth. |

An internal thread leads in on a semicircle from the hole's axis. A tool that does not fit the
hole, or a boss larger than the major diameter, is skipped with a warning. A multi-form tool
whose flutes are shorter than the thread is refused: choose **Single point** or shorten the
thread.

An M8 × 1.25 thread in a 6.8 mm tap drill hole: leave **Major diameter** at 0 (6.8 + 1.0825 ×
1.25 = 8.15 mm), 2 radial passes in 6061, 3 in stainless. The same feed note as Bore applies:
the feed is the tool centre's, as set.

## Back bore (interpolated)

Machines the far side of through holes from the near side: a back counterbore, spot face or
chamfer, with a tool small enough to pass the hole that circles the far edge with its head (a
lollipop, a slot cutter or a back-boring bar's head). The tool's head must be wider than its
neck. Select the holes on the Geometry tab; a hole that is not a through hole is skipped.

| Parameter | Default | What it does |
|---|---|---|
| **Feature** | Counterbore or spot face | What is cut on the far side: **Counterbore or spot face**, or **Chamfer**. |
| **Counterbore depth** | 2 | With a counterbore. Height of the counterbore above the far side; the top of the head stops there. |
| **Counterbore diameter** | 0 | With a counterbore. The counterbore's diameter. Must be set, larger than the hole. |
| **Chamfer width** | 0.5 | With a chamfer. Across the far side, from the hole's edge. |
| **Chamfer angle** | 45° | With a chamfer. From the hole's axis, 1° to 89°. |
| **Clearance below** | 2 | How far below the far side the head goes before it moves out or starts turning. |
| **Helix pitch** | 1 | With a counterbore. Rise per turn around it. |
| **Direction** | Climb | The way the tool goes around: climb or conventional. |

The tool goes down the hole's axis to below the far side, moves out on to the edge, circles it,
and comes back to the axis before it comes out. The Heights tab has the **Clearance**,
**Retract**, **Feed (R plane)** and **Top** heights; the depth comes from each hole and the
parameters above.

OxCAM checks that the tool's neck fits the hole all the way through, and refuses the toolpath
with the tool and the sizes when it does not. For the back-boring bar's own cycle, with the
spindle oriented, use [Back boring](holes.md#back-boring).
