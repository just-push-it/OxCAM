# Tool library

**Libraries > Tool Libraries** opens one window for the open project's tools and your tool
libraries. The start hub's **Tool libraries** button opens it too, and so do **Project Tools** and
**Tool Libraries** in the context menu of the project tree's **Tools**.

The list on the left has the project first (**This project**, with its tool count), then your
libraries, the default one first and in bold, each with its tool count. Each library shows its
folders under it. Click the project or a library to edit it on the right. The line at the bottom
of the window sums up that whole library, or the project's tools: "12 tools, 3 holders, no
problems." for example, or lists its problems in red. A filter does not change it.

With OxCAM installed on Windows, or as the app on macOS, a double-click on a `.ocamtools` file adds
the library to your list and opens the window on it.

[Libraries](libraries.md) says what the tool libraries have in common with the other libraries.

## Your libraries and the project's tools

A tool library is a `.ocamtools` file on your computer. A project keeps its own copy of every tool
it uses, with its holder and presets, inside the `.ocam` file. The project opens with the same
tools on another computer, and editing a library afterwards does not change the project's copy.
To change a tool for the project, edit it under **This project**.

OxCAM 0.5 saves tool libraries as file version 7. OxCAM 0.4.0 refuses such a file as made by a
newer version, so a library you save here no longer opens in 0.4.0. Libraries saved by 0.4.0 open
as before.

OxCAM does not list a library of its own. The install has a sample metric library,
`share/oxcam/tool-libraries/sample-metric.ocamtools`, with generic starting values, and one for lathes,
`sample-lathe-metric.ocamtools`, next to it. In the macOS app they are in
`OxCAM.app/Contents/Resources/tool-libraries`. Add them with **Import** if you want a starting
point.

Selecting a tool under **Tools** in the project tree shows its number, name, type, main sizes and
number of presets on the property page. **Edit project tools…** there opens this window on
**This project**.

The buttons under the list:

| Button | What it does |
|---|---|
| **New Library** | Asks for a name and makes an empty library file in the `tool-libraries` folder of [OxCAM's data folder](project-files.md#where-oxcam-keeps-its-files). |
| **Import** | A `.ocamtools` file is added to the list where it is, for example on a shared drive. A tool library exported from Autodesk Fusion as JSON is read into the library shown: see [Importing from Fusion](#importing-from-fusion). |
| **Rename** | Changes the library's name. The file keeps its name. |
| **Make Default** | The default library is listed first and opens first, for example from **Select from library…** on an operation. |
| **Remove From List** | Takes the library off the list. The file stays on disk. |

A right-click on a library in the list has **Rename Library**, **Make Default** and **Remove From
List** as well, under the [folder](#finding-a-tool) entries. A right-click on the empty part of
the list has **New Library** and **Import**.

A library file that is missing or cannot be read shows in red at the bottom of the list, with the
reason.

### Saving a library

**Library name**, above the tools, is how the library is listed here and in the tool pickers.

Edits to a library stay in the window until you press **Save**, and **Unsaved changes** shows
beside the library name until then. **Save As** writes the library to another file and adds that
file to the list. Use it to hand a library to someone else. Leaving a library with unsaved
changes asks whether to save them.

When another program or an AI agent has changed the library's file since you opened it here,
**Save** says so and asks whether to save this window's library over it.

Edits to the project's tools are applied when you leave **This project** or close the window, as
one step you can undo. If the project's tool list has problems (a tool number used twice, a tool
with no number), OxCAM asks whether to apply the changes anyway.

### Tool numbers

The **Number** is the tool's number on the machine, the T word in the program. In a library a
tool may have no number (**None**) or share a number with another tool. In the project every tool
needs a number of 1 or more, and no two tools can have the same one. A library tool copied into
the project keeps its number when it is free there; with no number, or one the project already
uses, it gets the next free number.

## Finding a tool

The **Tools** tab lists the library's tools with their number (**T**), **Name**, **Type** and
diameter (**Ø**). Click a column header to sort by it. Above the list:

- the search field matches the name, number, vendor and part numbers;
- the type list shows **All types**, a family (**Milling**, **Hole making**, **Turning**,
  **Probing**) or one type;
- **Diameter** from and to limits the diameters shown, and **Any** is no limit. With a limit set,
  turning tools are hidden.

The count beside the filters says how many tools show, "8 of 42 tools shown" for example. **Clear
Filters** shows every tool again. The type and diameter filters are kept between sessions.

In a library, the **Folder** button has **New folder**, **Rename folder**, **Delete folder** and
**Move selected tools to**, which lists the folders and **No folder**. A right-click on a folder
in the list on the left has the same entries. **New folder** makes the folder inside the folder
shown. A click on a folder shows its tools and those of the folders in it. Deleting a folder
keeps its tools in the library, in the folder above. The project's tools have no folders, so a
tool copied into the project leaves its folder behind.

## Adding a tool

**New Tool** adds a tool of the type you pick. **Duplicate** copies the selected tool, and
**Delete** deletes the selected tools. Changing a tool's **Type** starts it again from that type's
defaults at the same diameter and number. It keeps its presets, its stickout, and its holder when
the holder takes the new type.

The types, by family:

| Family | Types |
|---|---|
| **Milling** | Flat end mill, Ball end mill, Bull-nose end mill, Face mill, Chamfer mill, Engraver, Thread mill, Slot cutter, Dovetail cutter, Lollipop cutter, Form tool |
| **Hole making** | Drill, Spot drill, Centre drill, Reamer, Boring bar, Tap |
| **Turning** | Turning insert, Grooving insert, Threading insert, Parting insert, Bar puller |
| **Probing** | Probe |

The menu also has **Solid boring bar**: a one-piece carbide bar with no insert or holder, such as
a micro boring bar, set by the dimensions it is sold by. It is listed as a turning insert.

A new tool starts at a typical size in your preferred unit: 10 mm or 1/2 inch, a face mill 50 mm
or 2 1/2 inch, a slot cutter 30 mm or 1 1/2 inch, a dovetail cutter 20 mm or 1 inch. Its neck,
shank and body are sized from that diameter. It is named after its type and diameter and has one
starting cutting preset. A probe has none, because a probe does not cut.

The tool's page has four sections: **Tool** (**Number**, **Name**, **Type**, **Units**),
**Geometry**, **Holder** and **Material and vendor**. **Units** is the unit the tool's sizes and
cutting data are shown in, **Millimetres** or **Inches**. It changes only how they are shown. The
drawing on the right shows the tool in its holder, with the gauge line dashed. For a turning tool
it shows the insert in its holder, with the holder's dimension f.

### Geometry of milling and hole tools

Every milling and hole tool has **Diameter**, **Flute length**, **Overall length**, **Shank
diameter** and **Flutes** (1 to 64). **Shank diameter** at **Same as diameter** follows the
diameter. The other fields depend on the type:

| Type | Other fields |
|---|---|
| Flat end mill | **Corner chamfer**, **Neck diameter**, **Neck length** |
| Ball end mill | **Neck diameter**, **Neck length** |
| Bull-nose end mill | **Corner radius**, **Neck diameter**, **Neck length** |
| Face mill | **Corner radius**, **Lead angle**, **Body height**; **Flute length** is **Edge height**, and **Widest diameter** is worked out |
| Dovetail cutter | **Corner radius**, **Dovetail angle**, **Neck diameter**, **Neck length**; **Flute length** is **Cutting height** |
| Chamfer mill, Engraver | **Point angle**, **Tip diameter** |
| Drill, Spot drill | **Point angle** |
| Centre drill | **Point angle**, **Tip diameter**, **Pilot length** |
| Tap | **Thread pitch**, **Thread hand** |
| Thread mill | **Thread form**; **Thread pitch** for a multi-form cutter, **Finest pitch** and **Coarsest pitch** for a single-point one |
| Slot cutter, Lollipop cutter | **Neck diameter**, **Neck length** |
| Boring bar | **Point angle**, **Neck diameter**, **Neck length** |
| Reamer, Form tool | None |
| Probe | **Stylus diameter**, **Stylus length**, **Overall length**, **Stem diameter**, **Body diameter**, **Trigger offset**; no flutes |

**Neck diameter** at **None** is a tool with no neck. A flat end mill's **Corner chamfer** is a
45° chamfer at its corner, of that size along the bottom and up the side, and **None** is a sharp
corner. Toolpaths are laid out as for a sharp corner.

A face mill's **Lead angle** is how far the edge leans out from a square shoulder: 45° for most
face mills, 0° for a shoulder mill. Toolpaths are laid out with the **Diameter**, which is the
corner at the bottom. Above it a cutter with a lead angle is wider, up to the **Widest
diameter**, and cuts into a wall beside it. **Body height** is the height of the cutter body at
its widest diameter, which the simulation and the collision checks use above the cutting edge. At
**Same as the edge** it is the edge height.

A dovetail cutter's angle is the one it is sold by, 60° for a 60° cutter.

A thread mill's **Thread form** is **Multi-form: one pitch**, which has the whole thread's forms
on its flutes, or **Single point: a range of pitches**, which has one tooth form and cuts any
pitch between its finest and coarsest. With a single-point cutter the operation gives the pitch.

A tap's **Thread hand** is **Right hand** or **Left hand**. A left-hand tap runs the spindle in
reverse (M04) on the control's left-hand tapping cycle.

A probe's **Trigger offset** is how far the stylus ball travels past first contact before the
probe triggers, from your calibration. The ball's effective radius is its radius less this.

**Live tool** sets whether a drill, spot or centre drill, reamer, boring bar or tap turns itself
in a driven holder or stands still while the spindle turns the part. It is the setting for every
operation that uses the tool. On an XZ+C lathe, a cross-drilled hole needs a live drill; a drill
on the spindle centreline is static. A milling cutter is always live, a turning tool always
static. Milling on a lathe with a tool that is not live is refused, with a message telling you to
tick **Live tool**.

### Geometry of turning tools

| Type | Fields |
|---|---|
| Turning insert | **Insert shape**, **Inscribed circle**, **Nose radius**, **Thickness**, **Relief angle**, **Cutting edge angle** |
| Grooving insert, Parting insert | **Nose radius**, **Thickness**, **Relief angle**, **Width** |
| Threading insert | **Inscribed circle**, **Nose radius**, **Thickness**, **Relief angle**, **Thread pitch** |
| Bar puller | **Body diameter**, **Grip (depth of its jaws)**, **Overall length**, **Shank diameter**, **Largest bar** |

The inserts also have **Hand** (N, L or R) and **Orientation** (1 to 9). **Insert shape** is the
ISO 1832 shape letter, which gives the insert's corner angle and outline to the toolpaths and the
simulation. **Cutting edge angle** is the angle of the insert's leading edge to the feed towards
the chuck. Left at **As on a 93-95° holder**, it places the insert as such a holder would.

A turning insert also has a **Locking style** in the **Holder** section: how the insert is held,
by the hole it has. Only holders with a clamping that takes it are offered. The choices are
**Not set: any clamping**, **Cylindrical hole: lever or top and hole clamping (P, M)**, **No
hole: top clamping (C)** and **Countersunk hole: screw (S)**.

A solid boring bar has **Nose radius**, **Relief angle**, **Cutting edge angle** and **Hand**,
and these dimensions under the names catalogues use:

| Field | What it is |
|---|---|
| **Min. bore (ØD)** | The smallest bore it fits, from the tip to the back of the head. |
| **Shank (ØDMM)** | The shank's diameter. |
| **Head length (LH)** | The length of the head. |
| **Overall length (OAL)** | The bar's whole length. |
| **Max. overhang (OHX)** | How far it may reach out of its sleeve. A deeper toolpath is refused. At **Overall length** the whole bar may reach out. |
| **Centre to tip (S)** | From the shank's axis to the tip. |
| **Max. depth (T-MAX)** | The largest depth of cut. A roughing cut with more is refused. **Not stated** sets no limit. |

A solid boring bar has no holder.

### Material and vendor

**Material**, **Coating**, **Vendor**, **Part number**, **Product URL**, **Insert part number**,
**Insert URL** and **Comment** are for you. The search field matches the vendor and part numbers.

## Holders

Pick the tool's holder in the **Holder** section, or **(none)**. The list has the library's
holders for that kind of tool. For a turning insert it has only those that fit its shape,
inscribed circle, clearance and locking style. A line under the list says how many holders are
hidden for not fitting, and its tooltip says why for each. A tool whose holder no longer fits
keeps it, marked **(does not fit)**, with the reason under the list.

An ISO turning holder sets the insert's shape, inscribed circle, relief angle, cutting edge
angle, hand and orientation. Those fields are greyed out while the insert sits in it.

For a milling or hole tool:

- **Stickout** is how far the tool comes out of the holder, from the holder's face to the tip. At
  **Overall length** the whole tool sticks out.
- **Gauge length** is the assembly's length from the spindle gauge line to the tip: the stickout
  plus the holder's height. The machine's tool length, the simulation and the post use it.
  Typing a gauge length sets the stickout.

Set these to what you measure on the presetter. The simulation checks the holder against the
stock with them, so a wrong stickout gives a wrong
[holder collision check](simulation.md#collision-checks). A turning tool sits in its holder by
its insert and has no stickout or gauge length.

In the project's tools, the holder list also has **From library…**. It opens **Holder From
Library**, which lists the holders of your libraries that fit the tool and are not in the project
yet, with the library each is in. **Use Holder** copies the one you choose into the project and
gives it to the tool.

### The Holders tab

The **Holders** tab lists the library's holders with **Name**, **Holds** (Milling or Turning),
**Ø**, **Length** and the number of **Tools** that use each. The search field above the list shows
only the holders whose name, vendor, part number, comment or ISO designation contains what you
type, in any case. **Duplicate** copies the selected holder and **Delete** deletes the selected
ones. These two and **Copy to Project** skip any selected holder the search hides. A new or
imported holder stays shown and selected even when it does not match the search. Deleting a
holder that tools use leaves those tools with no holder, after asking.

**New Holder** adds one of these:

| Entry | What it is |
|---|---|
| **Turning: square shank (ISO 5608)** | A stick tool holder for indexable inserts, set by its designation. |
| **Turning: boring bar (ISO 5609)** | A round bar for indexable inserts, set by its designation. |
| **Turning: plain shank** | A rectangular shank set by its sizes, for grooving, threading and parting tools. |
| **Turning: plain bar** | A round bar set by its sizes, for inside grooving and threading tools. |
| **Milling: stepped holder** | A holder set by its dimensions or by its outline's points. |

Every holder has a **Name**, its **Units**, and **Holds**: **Milling and drilling tools** or
**Turning tools**. A tool's holder is picked among the holders of its kind. The **Vendor and
notes** section has **Vendor**, **Part number** and **Comment**. The line under the sections sums
the holder up: its length, the insert it takes or its widest diameter, how many tools use it,
and for a boring bar the smallest bore it goes into.

#### ISO turning holders

Type or paste the catalogue code in **Designation**, such as `PCLNR 2525M 12` or
`S25T-PCLNR 12`, and the fields below it fill in. A text that is not an ISO designation is
reported under the sections. Changing a field below changes the designation to match.

| Field | What it sets |
|---|---|
| **Holder** | **Square shank (ISO 5608)** or **Boring bar (ISO 5609)**. |
| **Bar material** | A boring bar's material: steel or carbide, with or without coolant. |
| **Clamping** | How the holder clamps the insert (the letter P, C, M or S), which decides the locking styles it takes. |
| **Insert shape** | The ISO 1832 shape letter of the inserts it takes. |
| **Style** | The tool style letter: the cutting edge angle and how the shank is offset. With the custom letter, **Cutting edge angle** sets the angle. |
| **Insert clearance** | The clearance letter: the relief angle of the inserts it takes. With the custom letter, **Clearance angle** sets it. |
| **Hand** | **R: right hand**, **L: left hand** or **N: either hand**. |
| **Height**, **Width** | The shank's section. A boring bar has **Diameter**. |
| **Length** | The length letter. With the custom letter, **Overall length** sets it. |
| **Insert size** | The size symbol: the length of the insert's side in whole millimetres, which gives the inscribed circle. |
| **Tip to back of shank (f)** | The distance from the back of the shank to the tip, measured across the shank. On a boring bar it is **Tip to bar's axis (f)**. The designation does not give it. OxCAM fills in the usual value for the size: check it against the holder's data sheet. |

#### Plain turning holders

A plain holder has **Holder** (**Shank, for outside and face cuts** or **Bar, for inside cuts**),
**Width or diameter**, **Tip to back of shank (f)** (**Tip to bar's axis (f)** on a bar) and
**Length**, measured from the tip along the holder.

#### Milling holders

A milling holder is an outline turned about the tool's axis. The **Outline** table has the
**Radius** and **Height** of each point, from the axis at the tool face (height 0) out and up to
the axis at the top. **Add point** and **Remove point** edit it.

**From dimensions** opens **Holder dimensions** and replaces the outline with a stepped one:

| Field | What it is |
|---|---|
| **Nose diameter** | At the tool face. |
| **Nose top diameter** | At the top of the nose, for a tapered nose such as a shrink-fit or collet chuck. 0 is a straight nose. |
| **Nose length** | The length of the nose. |
| **Body diameter** | 0 is a holder with no body. |
| **Body length** | The length of the body. |
| **Flange diameter** | The diameter of the flange. |
| **Flange length** | Up to the gauge line. |

**Gauge line** is the height above the tool face where the holder seats against the spindle
face. The gauge lengths of the tools in the holder are measured from it. Above it the outline is
the taper inside the spindle, drawn lighter and never checked for collisions. **Set at selected
point** and **Top** put the gauge line at the point selected or at the top of the outline.

### Importing a holder from STEP

**Import STEP** turns a vendor's solid model of a holder into an outline. In the dialog:

| Field | What it sets |
|---|---|
| **Axis** | The model axis the holder turns about: **Automatic**, **Model X**, **Model Y** or **Model Z**. |
| **Tool end** | The end of the model along the axis that the tool comes out of: **Automatic**, **Low end** or **High end**. **Automatic** takes the end farther from the flange. |
| **Units** | The unit the holder's dimensions are shown and entered in. |
| **Gauge length** | From the tool end to the gauge line, the spindle face. **Top of flange** puts it where the widest part ends, the usual place. **Whole model** takes the model's whole length. |
| **Keep the taper above the gauge line** | Keeps the part inside the spindle in the outline, drawn lighter and never checked for collisions. Off, the outline stops at the gauge line. |

The dialog says what it found: the model's length along the axis, the end the tool comes out of,
the outline's length and largest diameter, and where the gauge line is. When the model is not
round about the axis chosen, it says so and asks you to choose another axis.

## Cutting presets

A tool's cutting presets hold its speeds, feeds and depths of cut, one preset per workpiece
material or job: "6061 roughing" and "6061 finishing" for a 10 mm 3-flute end mill, for example.
Operations take their speeds and feeds only from a preset.

The **Cutting presets** section under the drawing lists the tool's presets, each on one line with
its name, material group and cutting speed. Its tooltip has the rest of its values. **Edit
Presets**, or a double-click on a preset, opens the **Cutting Presets** dialog of the tool.
**Add Preset** opens it with a preset added, named "New preset", that starts from generic values
for the tool type. Replace them with your tool vendor's data.

The dialog lists the presets on the left, with **Add**, **Duplicate**, **Delete** and two arrow
buttons. The first preset in the list is the one new operations choose, and the arrows move a
preset up or down. **OK** keeps the changes to the presets and **Cancel** drops them.

The **Preset** group has **Name**, **Material** and **Coolant**. **Material** is an ISO 513
group or your own text:

| Group | Material |
|---|---|
| P | Steel |
| M | Stainless steel |
| K | Cast iron |
| N | Non-ferrous: aluminium, copper, plastics |
| S | Heat-resistant alloys, titanium |
| H | Hardened steel |

Under **Coolant**, tick the coolants the preset turns on together: **Flood**, **Mist**, **Air
blast**, **Through spindle**, **Air through spindle**, **MQL** and **Vacuum**. With none ticked
the coolant is off. An operation can use the preset only if its [machine](machines.md) has that
coolant, or that set as one of its coolant groups.

### Speed and feed

| Field | What it is |
|---|---|
| **Cutting speed** | vc, at the tool's diameter. |
| **Spindle speed** | n, worked out from the cutting speed and the diameter. Typing it sets the cutting speed. |
| **Feed per tooth** | fz, the chip load. On a turning tool this is **Feed per revolution**. |
| **Feed rate** | vf = fz × flutes × n. Typing it sets the feed per tooth. |
| **Plunge feed** | The feed of plunges straight down into material. |
| **Ramp feed** | The feed of ramps and helixes into material. |
| **Lead feed** | The feed of the lead-in and lead-out moves on and off the wall. |
| **Link feed** | The feed of 3D roughing's moves at depth from one cut to the next, where they cut nothing. A new tool or preset starts it at the ramp feed. Tool libraries and projects saved before this field existed have 0 here, and until you set it 3D roughing refuses to generate a toolpath that links at depth. Opening such a project lists those 3D roughing operations under "Check these operations". |
| **Ramp angle** | The steepest ramp or helix entry. |

Cutting speed and spindle speed are one value shown two ways, and so are feed per tooth and feed
rate. The plunge, ramp, lead and link feeds are values of their own. OxCAM shows each as a percentage
of the feed rate beside it ("50 % of the feed") and never works them out from it.

A turning tool has no spindle speed, feed rate, plunge, ramp, lead or link feed and no ramp angle in
its preset, because a lathe holds the cutting speed constant at the surface. What it has depends
on its type:

| Tool | Fields |
|---|---|
| Turning insert | **Cutting speed**, **Feed per revolution**, **Lead feed per revolution** (the feed of the lead-in and lead-out moves on and off the cut) |
| Grooving insert, Parting insert | **Cutting speed**, **Feed per revolution**, **Part-off end feed** (the feed per revolution over the end of a part-off, as the part comes off; the operation sets over how much) |
| Threading insert | **Cutting speed**, **Feed per revolution** |
| Bar puller | **Feed onto the bar** and **Pull feed**, the feed rate of the pull with the chuck open. It has no depths of cut. |

### Depths of cut

**Axial (step down)** is ap, the step down of roughing operations. On a turning tool it is the
**Depth of cut**, and the only depth. **Radial (stepover)** is ae, the stepover of clearing
operations. Beside them the dialog shows ap as a multiple of the diameter ("1.50 × D") and ae as
a percentage of it ("40 % of D"). **Removal rate** shows in cm³/min or in³/min once both depths
and the feed rate are set. An operation that steps by a depth the preset leaves at **Not set**
refuses to generate until you set it in the preset or on the operation.

The speed, feed and depth fields take a formula worked out from the tool's sizes, such as
`#tool_diameter * 0.4` for the stepover: see [Formulas and variables](formulas.md). A turning
insert's formulas use `#tool_corner_radius` for its nose radius, `#tool_pitch` for a threading
insert's pitch and `#tool_width` for a grooving or parting insert's width.

### When a value is 0

OxCAM never fills in a speed or feed you left at 0. The presets dialog lists what is missing in
red under the fields:

| Message | When |
|---|---|
| "No cutting speed: operations cannot use this preset." | **Cutting speed** is 0. |
| "No feed per tooth: operations cannot use it." | **Feed per tooth** is 0. On a turning tool it reads "No feed per revolution". |
| "No plunge feed: operations that plunge into material will not generate." | **Plunge feed** is 0. |
| "No ramp feed: operations that ramp or helix into material will not generate." | **Ramp feed** is 0. |
| "No lead feed: operations with lead moves (contours, chamfers) will not generate." | **Lead feed** is 0. |
| "No lead feed per revolution: facing, roughing and finishing will not generate." | A turning insert's **Lead feed per revolution** is 0. |
| "No part-off end feed: part-offs with an end distance will not generate." | A grooving or parting insert's **Part-off end feed** is 0. |
| "No feed onto the bar: bar pulls will not generate." | A bar puller's **Feed onto the bar** is 0. |
| "No pull feed: bar pulls will not generate." | A bar puller's **Pull feed** is 0. |
| "No link feed: 3D roughing that links from one cut to the next at depth will not generate." | The **Link feed** is 0. Tool libraries from before 0.5.0 have 0 there. |
| "The stepover is wider than the tool." | **Radial (stepover)** is more than the diameter. |

A tap and a threading insert get only the cutting speed message: the dialog does not ask them
for a feed per tooth or revolution, or a tap for plunge, ramp, lead and link feeds. A formula
that cannot be worked out is listed there too, with its field and the reason.

An operation that needs a value at 0 refuses to generate, and its message names the value, the
preset and the tool, for example "the toolpath ramps in but the ramp feed of the cutting preset
'Aluminium roughing' of T1 is 0: set it in the preset or in the operation's speeds and feeds."
[Troubleshooting](troubleshooting.md) has more on these messages.

## How an operation gets its tool and preset

An operation's **Cutting** tab picks a **Tool** among the project's tools of the kind the operation
uses, and a **Cutting preset** among that tool's presets. Choosing a tool gives the operation the
tool's first preset.

**Select from library…** at the top of the tool list opens the tool library window on the default
library. Pick a tool, and a preset if you want one other than the first, then **Select**: the
tool is copied into the project with its holder, and the operation uses it. A project that has
that tool already keeps its own copy.

The pencil button beside the tool list, **Edit Tool**, opens the window on **This project** with the
operation's tool and preset selected. What you change there is the project's copy of the tool, so
every operation in the project that uses it gets the change. The library file does not.

To copy tools without an operation, select them in a library and press **Copy to Project**. They
are copied with the holders they use. On the **Holders** tab, **Copy to Project** copies the
selected holders, and leaves those the project already has as they are.

A new operation takes the tool of the operation before it when that tool suits it, else the
project's first tool that suits it. A turning operation never starts with a milling tool, nor the
reverse.

The speeds and feeds on the **Cutting** tab start from the preset, and a value changed there
applies to that operation only. **Reset to preset** puts them back. See
[Operations](operations.md).

## Importing from Fusion

**Import** reads tool libraries exported from Autodesk Fusion as JSON into the library shown,
each file's tools in a folder named after the file. Select one of your libraries first: the tools
cannot go into the project's list directly. Save the library afterwards.

Every value is taken as the file states it. A value the file does not give stays at 0, and no
speed or feed is made up. A tool of a type OxCAM does not have is left out, and so is a tool whose
unit is not `millimeters` or `inches`. Importing the same file again does not add its tools twice.

### The import report

The **Import report** window opens after the import and stays open beside the library while you
go through it. Its first lines say how many tools and holders were imported, from how many files
and into which library, and how many tools were in the library already and stay as they are. A
file that could not be read is named in red ("Could not import ...").

The notes have three columns, **Tool**, **Note** and **File**, in up to four groups. Each group's
title ends with its number of notes:

| Group | What is in it |
|---|---|
| **Need a value before they can be used** | Imported tools that need a value before an operation can use them. |
| **Left out of the library** | Tools and holders of the file that were not imported. |
| **Usable, with values to check** | Imported tools that are usable, with values the file does not give or disagrees on. |
| **Imported differently from the file** | What was imported as something other than what the file states. |

A note about a preset starts with "Preset" and the preset's name. A note about a whole file shows
**(the whole file)** in the **Tool** column.

Double-click a note, or select it and press **Show Tool**, to go to its tool in the library, even
when the filters would hide it. A note in **Left out of the library** has no tool to show.
**Copy** puts the report on the clipboard as text.

With nothing to note, the window says "Everything was imported as the files state it.", or
"Nothing was added to the library." when no tool or holder was imported.
