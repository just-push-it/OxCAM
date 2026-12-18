# Operations

An operation is one toolpath in a setup: a tool, its speeds and feeds, what it cuts and how.
The setup runs its operations in the order of the project tree.

## Adding an operation

**Setup > Add Operation** has a submenu for each group of operations. The same groups are
buttons in the **Toolpaths** section of the toolbar (**2D ▾**, **Holes ▾** and so on), and in
the menu you get when you right-click a setup in the project tree (**Add Operation**).

The new operation goes into the current setup, with the parameters you saved for its type
(see [Your own defaults](#your-own-defaults)). With no setup in the project, OxCAM adds one first.
The project tree selects the new operation and its page opens in the property panel.

Hold the pointer over an operation in the menu to see what it is for.

| Group | Operations | Page |
|---|---|---|
| 2D | Facing, 2D pocket, 2D contour, Chamfer, 2D trace, Plunge roughing, Bore, Thread milling, Back bore (interpolated) | [2D milling](operations/milling-2d.md) |
| Holes | Drilling, Tapping, Back boring | [Holes](operations/holes.md) |
| 3D | 3D roughing, 3D parallel finishing, 3D contour finishing, 3D waterline finishing, 3D flat area finishing, 3D steep and shallow finishing, 3D pencil finishing, 3D edge break | [3D milling](operations/milling-3d.md) |
| Multi-axis | Wrapped pocket, Wrapped contour, 5-axis finishing, 5-axis swarf | [Multi-axis](operations/multi-axis.md) |
| Turning | Face, Rough, Finish, Groove, Thread, Part off, Bar pull, Sub-spindle transfer, Bore soft jaws; then Drilling, Tapping and Bore on the spindle axis | [Turning](operations/turning.md) |
| Probing | Surface, Web or pocket width, Bore or boss centre, Outside or inside corner, Feature check | [Probing](operations/probing.md) |
| G-code | Optional stop (M01), Program stop (M00), Dwell, Comment or message, Raw G-code, From snippet… | [G-code inserts](operations/gcode-inserts.md) |

The Turning submenu ends with **Drilling**, **Tapping** and **Bore**, the same operations as in
the 2D and Holes groups: on a lathe they drill on the spindle axis
([Holes](operations/holes.md#drilling-on-a-lathe)).

### Pinning an operation to the toolbar

Each operation is a command, like the menu entries. **Edit > Preferences > Toolbar** lists the
commands: select one, for example **2D pocket** under **Add Operation: 2D**, and click **Pin →**.
It gets a button in the **Pinned** section at the right end of the toolbar.
**Move Up** and **Move Down** set the order. **Edit > Preferences > Keyboard Shortcuts** gives a
command a key.

### Your own defaults

**Edit > Preferences > Operation Defaults** keeps the values new operations of each type start
with: say every 2D contour with **Spring pass** on and a 0.5 mm **Lead radius**. Only the values
you change there are kept. The others follow the strategy's defaults and the tool's cutting
preset.

## The operation page

Select an operation in the project tree. Its page starts with:

- **Name**: the name in the project tree. The posted program names the operation with it in a
  comment.
- **Comment**: a note of your own, kept with the project.
- **Type**: the kind of operation.
- **Enabled**: a disabled operation generates no toolpath and is left out of the simulation and
  the posted program.

The rest is on five tabs: **Cutting**, **Geometry**, **Orientation**, **Heights** and
**Settings**. A tab shows only the fields that matter for the values set on the others: a ramp
angle only with a ramp or helix entry, the tab fields only with **Holding tabs** on.

The numeric parameters, the speeds and feeds and the height offsets take a formula in place of
a number, such as `#tool_diameter * 0.4` ([Formulas and variables](formulas.md)). Lengths show
in the project's unit: inches in an inch project.

## Cutting

**Tool** lists the project's tools of the operation's kind: milling tools for milling
operations, turning tools for turning, probes for probing. **Select from library…** opens the
tool library; the tool you choose there is copied into the project and the operation uses it.
See [Tool library](tool-library.md).

**Cutting preset** is the tool's cutting data for a material or a process. Choosing a tool picks
its first preset. The fields under it start at the preset's values. A value you change here
applies to this operation only and leaves the preset alone. **Reset to preset** puts all of them
back.

For a milling tool:

| Field | What it is |
|---|---|
| **Cutting speed** | Surface speed of the cutting edge (vc). |
| **Spindle speed** | The cutting speed at the tool's diameter, in rpm. It is the same value as the cutting speed: change either. |
| **Feed per tooth** | Chip load (fz). |
| **Feed rate** | Feed per tooth × flutes × spindle speed. The same value as the feed per tooth. |
| **Axial depth (ap)** | The step down. The 2D operations show it on the Settings tab instead, as **Step down**, when **Multiple step downs** is on. |
| **Radial depth (ae)** | The stepover. |
| **Plunge feed rate** | Feed for plunges straight down into the material. |
| **Ramp feed rate** | Feed for ramps and helixes into the material. |
| **Lead feed rate** | Feed for the leads on to and off the wall. |
| **Link feed rate** | 3D roughing only: feed for the links at depth from one cut to the next that cut nothing. Links that cut run at the feed rate. |
| **Coolant** | The machine's coolants and coolant groups. The preset gives it; a choice here applies to this operation. |

Drilling and boring cycles show **Feed per revolution** and **Plunge feed rate** in place of
the feed per tooth and feed rate. A tap shows its **Feed**, its thread pitch × the spindle
speed, as a value you read: change the spindle speed, or the tap's pitch in the tool library.
Turning tools show feeds per revolution and the spindle settings of
[Turning](operations/turning.md).

Hole cycles put their cycle settings on this tab too: the **Cycle**, the **Peck depth**, the
**Dwell** ([Holes](operations/holes.md)).

!!! warning "Zero means zero"
    OxCAM never fills in a speed or a feed. The G-code carries the values on this tab exactly
    as they show. A feed the toolpath needs that is 0 stops the toolpath from being generated,
    with a message that names it, for example *the toolpath plunges but the plunge feed of the
    cutting preset 'Aluminium' of T3 is 0*. Set it here or in the preset. A spindle speed of 0
    is refused the same way.

## Geometry

The Geometry tab lists what the operation cuts: faces, edges, contours or holes, depending on
the operation. Click **Select**, then click faces or edges in the 3D view to add them or take
them out; **Done** or ++esc++ finishes. Faces and edges you selected in the view before clicking
**Select** go straight into the list. **Remove** takes out the rows selected in the list,
**Clear** all of them. Clicking a row shows its geometry in the view.

What a click takes depends on the operation:

| Operation | Takes |
|---|---|
| 2D pocket, Plunge roughing | Floor faces. |
| 2D contour | Faces (their outline) or edges. Under **Contour mode**, **Closed** takes an edge's whole outline with one click, and a face's outline with its holes; ++shift++-click takes one edge. **Open** builds an open contour: click edges one after another, each joining an end of the last, then ++enter++, a double-click or **Finish**. |
| Chamfer | Horizontal edges, one outline per click, with the same **Contour mode**. |
| 2D trace | Edges, one at a time. Edges that meet run on as one chain, open or closed. |
| Holes and the helical 2D hole operations | Hole faces (bosses for an external thread). See [Holes](operations/holes.md#selecting-the-holes). |

Each contour of a 2D contour or a chamfer runs on the side away from the part. The gear button
on its row (or a double-click on the row) opens its settings: **Reverse side** cuts it on the
side toward the part, and an open contour has **Extend start** and **Extend end**, how far the
cut runs on past its ends. The view shows the side and the way the tool goes.

2D contour and 2D trace have a **Start point**: **Pick** a vertex or a vertical edge, and the cut
starts next to it. **Automatic** lets OxCAM choose. The ✕ button goes back to automatic.

The 3D operations take a machining boundary here instead (selected faces, contours, a sketch,
the part silhouette or a bounding box): see [3D milling](operations/milling-3d.md).

## Orientation

The Orientation tab turns the operation's tool axis away from the setup's WCS: for 3+2 work on a
4th axis, or for holes in a side face. **Z ⟂ face** points the tool axis along the normal of a
planar face you pick; **X ∥ edge** turns the operation's X along a straight edge. **Tilt**,
**Lean** and **Spin** show the turns and take typed values. **Reset orientation** goes back to
the setup's WCS. **Indexed to** shows the rotary positions the machine indexes to for the
operation. See [Setups](setups.md) and [Multi-axis](operations/multi-axis.md).

## Heights

Each height is a reference plus an offset. Choose the reference in the list, type the offset
next to it (added along the WCS Z), or choose **Picked face / edge…** or click **Pick** to
measure it from a face or edge: the selected one, or the next one you click. A picked height
shows its feature under the row (*Face 12 · Z -8.000*); hover it to see it in the view, and ✕
goes back to the usual reference with the offset kept. With the Heights tab open, the view
shows the heights as planes; hovering a row picks out its plane.

| Height | What it is | Default |
|---|---|---|
| **Clearance** | Safe height for rapids between regions and to and from the operation. | Retract height + 5.08 mm |
| **Retract** | The height the tool rapids to between cuts within the operation. | Top of stock + 5.08 mm |
| **Feed** | Where the rapid down to the operation's top ends and feeding starts. Lower levels start just above the level before. | Retract height + 0 |
| **Top** | Top of the material the operation cuts. | Top of stock for Facing, 2D pocket, Plunge roughing and 3D roughing; top of part for the others |
| **Bottom** | The final depth. | Top of part for Facing; the selected geometry (the floor or the outline) for 2D pocket, Plunge roughing and 2D contour; bottom of part for the others |

The references are **Top of stock**, **Bottom of stock**, **Top of part**, **Bottom of part**,
**Selected geometry** (the floor or edges on the Geometry tab), **WCS zero**, the other heights
(**Clearance height**, **Retract height**, **Top height**) and a **Picked face / edge**. Each row
offers the ones that make sense for it.

Not every operation has a Top and a Bottom: a chamfer goes as deep as its width, a trace as
deep as its **Depth**. Hole operations have a **Feed (R plane)** and a Bottom measured from each
hole: see [Holes](operations/holes.md#heights-for-holes).

The Heights tab also holds:

- **Entry gap** (default 1 mm) on the operations that ramp, helix or plunge into the material
  level by level: how far above the material each entry starts. The Feed height is where the
  rapid ends; the tool feeds on down from there to the entry gap and enters. An entry gap above
  the retract height is lowered to it, with a warning.
- **Collisions**, what OxCAM does where the tool, its shank or its holder would come within the
  setup's fixture clearance of the fixtures or workholding, or the shank or holder within the
  holder gap of the part. **Avoid / trim** (default) leaves those stretches out of a 3-axis
  toolpath and lifts over them. **Fail** refuses the toolpath and names the
  place. **Disabled** checks nothing. **Holder gap** (default 1 mm) is the closest the holder,
  and a shank wider than the flutes, may come to the part. **Shank / neck** (on by default) also
  keeps the neck, and a shank no wider than the flutes, off the part.

## Settings

The Settings tab has the operation's own parameters: stock to leave, entry, direction, passes,
leads and the rest. Each operation's page lists them with their defaults. Hold the pointer over
a field's label to read what it does.

### Stock to leave

The roughing operations leave stock for a finish pass: **Radial stock to leave** on the walls,
**Axial stock to leave** on the floors. 0.3 mm radial and 0.1 mm axial is a common choice for
aluminium with a 10 mm end mill; leave more with a long tool that deflects. A 2D contour takes a
negative radial value, which cuts past the outline.

### Entry, leads and ramps

How the tool gets into the material is a choice on each operation that needs one:

- **Helix (circular)**: down on a helix of the **Helix radius** (80% of the tool radius while not
  set) at the **Ramp angle**.
- **Ramp along path**: down along the cut at the ramp angle.
- **Plunge**: straight down at the plunge feed. Use it with a centre-cutting tool or over a
  pre-drilled hole.

The **Ramp angle** is the cutting preset's ramp angle while you leave it unset here, else 2°.

Contours and chamfers lead on to the wall and off it on arcs: the **Lead radius** in the plane of
the cut, and a **Vertical lead-in radius** and **Vertical lead-out radius** that sweep the tool
down on to the start of the cut and lift it off the end, so it leaves no mark. While you leave
them unset they follow the tool's size. 0 makes the move straight. A lead that would gouge the
part is taken out, with a warning.

### Smoothing

**Smoothing (arcs)**, on by default on the 2D pocket, contour, chamfer and trace and on the 3D
roughing and finishing operations, writes arcs (G2/G3) and long lines in place of runs of short moves, within the
**Smoothing tolerance** (default 0.005 mm). Turn it off for a control without arc moves: arcs
then go out as short lines.

### Post options

When the setup's post has options for each operation, they are at the bottom of the Settings
tab. See [Post processors](posts/README.md).

## Generating the toolpaths

OxCAM generates an operation's toolpath in the background when the operation, its tool or
anything it depends on changes, and draws it in the 3D view. The **Toolpath Display** buttons on
the toolbar show the toolpaths of every operation (**All**), of the selected one
(**Selected**) or none (**Hidden**).

To generate again, right-click the operation and choose **Regenerate Toolpath**, or use
**Setup > Regenerate Toolpaths** for the whole setup. Projects save their toolpaths, so a
project you reopen shows them without generating them again.

Right-click an operation and choose **Show Toolpath Data** to read its moves in program order,
with their feeds as the toolpath holds them. A canned cycle is one row, its depths and pecks in
the row's details.

### Toolpath messages

The box at the top of the operation's page says what went wrong or what to look at:

- **No toolpath**, in red, with the reason, such as *choose a tool for this operation*, a feed
  at 0 or no holes selected. The operation has no toolpath until you fix it.
- **Runs into …: not posted**, in red, or **Closer to … than its clearance**: where the tool
  reaches the fixtures or the workholding. Click a place in the list to see it in the
  simulation.
- **N warning(s)**, in amber: the toolpath is there, with something to check, such as *the tool
  does not fit in the pocket*, *lead-in/out removed where it would gouge the part* or *a hole is
  deeper than the tool's flute length*.

## Managing operations

Right-click an operation in the project tree:

- **Enabled** turns it on and off, as the checkbox on its page does.
- **Duplicate** adds a copy after it.
- **Copy** (++ctrl+c++) and **Paste** (++ctrl+v++) copy operations to another place in the same
  project: after the selected operation, at the end of the selected folder, or at the end of the
  selected setup. Toolpaths copied from another project do not paste.
- **New Folder** and **Group in Folder** keep operations together, for example all the work on
  one face. On a mill, **Group in Pattern** puts them in a pattern folder: they are machined at
  every instance of the pattern its page sets.
- **Simulate** (++f5++) simulates the setup, starting where the operation starts. **Post
  Selected** posts the selected operations as a program.
- **Delete** (++del++).

With several operations selected, the menu applies to all of them.

Drag an operation up or down the project tree to change where it runs, or into another folder or
setup. The order also sets what rest machining cuts: an operation with **Rest machining** on
cuts only what the setup's earlier operations left.
