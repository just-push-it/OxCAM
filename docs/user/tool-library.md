# Tool library

**Libraries > Tool Libraries** opens one window for the open project's tools and your tool
libraries. The start hub's **Tool libraries** button opens it too, and so do **Project Tools** and
**Tool Libraries** in the context menu of the project tree's **Tools**.

The list on the left has the project first (**This project**, with its tool count), then your
libraries, the default one first and in bold. Each library shows its folders under it. Click the
project or a library to edit it on the right.

## Your libraries and the project's tools

A tool library is a `.ocamtools` file on your computer. A project keeps its own copy of every tool
it uses, with its holder and presets, inside the `.ocam` file. The project opens with the same
tools on another computer, and editing a library afterwards does not change the project's copy.
To change a tool for the project, edit it under **This project**.

OxCAM does not list a library of its own. The install has a sample metric library,
`share/oxcam/tool-libraries/sample-metric.ocamtools`, with generic starting values. Add it with
**Import** if you want a starting point.

The buttons under the list:

| Button | What it does |
|---|---|
| **New Library** | Asks for a name and makes an empty library file in OxCAM's application data folder. |
| **Import** | A `.ocamtools` file is added to the list where it is, for example on a shared drive. A tool library exported from Autodesk Fusion as JSON is read into the library shown: see [Importing from Fusion](#importing-from-fusion). |
| **Rename** | Changes the library's name. The file keeps its name. |
| **Make Default** | The default library is listed first and opens first, for example from **Select from library…** on an operation. |
| **Remove From List** | Takes the library off the list. The file stays on disk. |

A library file that is missing or cannot be read shows in red at the bottom of the list, with the
reason.

### Saving a library

Edits to a library stay in the window until you press **Save**; **Unsaved changes** shows beside
the library name until then. **Save As** writes the library to another file and adds that file to
the list; use it to hand a library to someone else. Leaving a library with unsaved
changes asks whether to save them.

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
- **Diameter** from and to limits the diameters shown; **Any** is no limit.

**Clear Filters** shows every tool again. The type and diameter filters are kept between
sessions.

In a library, **Folder** makes, renames and deletes folders and moves the selected tools into
one. A click on a folder in the list on the left shows its tools and those of the folders in it.
Deleting a folder keeps its tools in the library, in the folder above. Folders only organise a
library: a tool copied into the project leaves its folder behind.

## Adding a tool

**New Tool** adds a tool of the type you pick. **Duplicate** copies the selected tool, and
**Delete** deletes the selected tools. Changing a tool's **Type** starts it again from that type's
defaults at the same diameter and number, and keeps its presets.

The types, by family:

- **Milling:** Flat end mill, Ball end mill, Bull-nose end mill, Face mill, Chamfer mill,
  Engraver, Thread mill, Slot cutter, Dovetail cutter, Lollipop cutter, Form tool.
- **Hole making:** Drill, Spot drill, Center drill, Reamer, Boring bar, Tap.
- **Turning:** Turning insert, Grooving insert, Threading insert, Parting insert, Bar puller.
- **Probing:** Probe.

The menu also has **Solid boring bar**: a one-piece carbide bar with no insert or holder, such as
a micro boring bar, set by the dimensions it is sold by.

The tool's page has four sections: **Tool** (**Number**, **Name**, **Type**, **Units**),
**Geometry**, **Holder** and **Material and vendor**. **Units** is the unit the tool's sizes and
cutting data are shown in, millimetres or inches; it changes only how they are shown. The
drawing on the right shows the tool in its holder, with the gauge line dashed.

### Geometry of milling and hole tools

Every milling and hole tool has **Diameter**, **Flute length**, **Overall length**, **Shank
diameter** and **Flutes**. **Shank diameter** at **Same as diameter** follows the diameter. The
other fields depend on the type:

| Type | Other fields |
|---|---|
| Flat end mill | **Corner chamfer**, **Neck diameter**, **Neck length** |
| Ball end mill | **Neck diameter**, **Neck length** |
| Bull-nose end mill | **Corner radius**, **Neck diameter**, **Neck length** |
| Face mill | **Corner radius**, **Lead angle**, **Body height**; **Flute length** is **Edge height**, and **Widest diameter** is worked out |
| Dovetail cutter | **Corner radius**, **Dovetail angle**, **Neck diameter**, **Neck length**; **Flute length** is **Cutting height** |
| Chamfer mill, Engraver | **Point angle**, **Tip diameter** |
| Drill, Spot drill | **Point angle** |
| Center drill | **Point angle**, **Tip diameter**, **Pilot length** |
| Tap | **Thread pitch**, **Thread hand** |
| Thread mill | **Thread form**; **Thread pitch** for a multi-form cutter, **Finest pitch** and **Coarsest pitch** for a single-point one |
| Slot cutter, Lollipop cutter | **Neck diameter**, **Neck length** |
| Boring bar | **Point angle**, **Neck diameter**, **Neck length** |
| Probe | **Stylus diameter**, **Stylus length**, **Overall length**, **Stem diameter**, **Body diameter**, **Trigger offset**; no flutes |

A face mill's **Lead angle** is how far the edge leans out from a square shoulder: 45° for most
face mills, 0° for a shoulder mill. A dovetail cutter's angle is the one it is sold by, 60° for a
60° cutter. A left-hand tap runs the spindle in reverse (M04) on the control's left-hand tapping
cycle.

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

Turning tools also have **Hand** (N, L or R) and **Orientation** (1 to 9). **Insert shape** is the
ISO 1832 shape letter. **Cutting edge angle** left at **As on a 93-95° holder** places the insert as such a holder
would; an ISO holder sets it. A turning insert also has a **Locking style** (how the insert is clamped,
by the hole it has), which limits the holders offered to those whose clamping takes it.

A solid boring bar has **Min. bore (ØD)**, **Shank (ØDMM)**, **Head length (LH)**, **Overall
length (OAL)**, **Max. overhang (OHX)**, **Centre to tip (S)** and **Max. depth (T-MAX)**, the
names catalogues use. A toolpath deeper than the overhang, or a roughing cut deeper than the
maximum depth, is refused.

### Material and vendor

**Material**, **Coating**, **Vendor**, **Part number**, **Product URL**, **Insert part number**,
**Insert URL** and **Comment** are for you. The search field matches the vendor and part numbers.

## Holders

Pick the tool's holder in the **Holder** section. The list has the library's holders for that kind
of tool; for a turning insert, only those that fit its shape, inscribed circle, clearance and
locking style. An ISO turning holder sets the insert's hand, orientation and cutting edge angle,
and those fields are greyed out while the insert sits in it.

For a milling or hole tool:

- **Stickout** is how far the tool comes out of the holder, from the holder's face to the tip. At
  **Overall length** the whole tool sticks out.
- **Gauge length** is the assembly's length from the spindle gauge line to the tip: the stickout
  plus the holder's height. The machine's tool length, the simulation and the post use it.
  Typing a gauge length sets the stickout.

Set these to what you measure on the presetter. The simulation checks the holder against the
stock with them, and the holder collision check is only as good as these numbers.

In the project's tools, the holder list also has **From library…**: it lists the holders of your
libraries that fit the tool and copies the one you choose into the project.

### The Holders tab

The **Holders** tab lists the library's holders with **Name**, **Holds**, **Ø**, **Length** and
the number of **Tools** that use each. **New Holder** adds:

- **Turning: square shank (ISO 5608)** and **Turning: boring bar (ISO 5609)**, set by their ISO
  designation;
- **Turning: plain shank** and **Turning: plain bar**, set by their sizes, for grooving,
  threading and parting tools;
- **Milling: stepped holder**, set by its dimensions or its outline's points.

For an ISO turning holder, type or paste the catalogue code in **Designation**, such as
`PCLNR 2525M 12` or `S25T-PCLNR 12`, and the fields below it fill in.

A milling holder is an outline turned about the tool's axis: the radius and height of each point,
from the axis at the tool face (height 0) up to the axis at the top. **From dimensions** replaces
the outline with a stepped one from a nose, body and flange. **Gauge line** is the height where
the holder seats against the spindle face; above it the outline is the taper inside the spindle,
drawn lighter and never checked for collisions. **Set at selected point** and **Top** put the
gauge line at the point selected or at the top of the outline.

Deleting a holder that tools use leaves those tools with no holder, after asking.

### Importing a holder from STEP

**Import STEP** turns a vendor's solid model of a holder into an outline. In the dialog:

- **Axis**: the model axis the holder turns about, or **Automatic**.
- **Tool end**: the end the tool comes out of. **Automatic** takes the end farther from the
  flange.
- **Gauge length**: from the tool end to the gauge line. **Top of flange** is the usual place;
  **Whole model** takes all of it.
- **Keep the taper above the gauge line**: keeps the part inside the spindle in the outline,
  drawn lighter and not checked for collisions. Off, the outline stops at the gauge line.

The dialog warns when the model is not round about the axis chosen.

## Cutting presets

A tool's cutting presets hold its speeds, feeds and depths of cut, one preset per workpiece
material or job: "6061 roughing" and "6061 finishing" for a 10 mm 3-flute end mill, for example.
Operations take their speeds and feeds only from a preset.

**Add Preset** adds one, starting from generic values for the tool type; replace them with your
tool vendor's data. **Edit Presets**, or a double-click on a preset, opens the presets of the
tool. The first preset in the list is the one new operations choose: move a preset with the arrow
buttons.

The **Preset** group has **Name**, **Material** (an ISO 513 group, P, M, K, N, S or H, or your own
text) and **Coolant**: tick the coolants the preset turns on together, none for coolant off. An
operation can use the preset only if its machine has that coolant, or that set as one of its
coolant groups.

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
| **Link feed** | The feed of 3D roughing's links at depth from one cut to the next that cut nothing. In a tool library or project saved before it existed it is 0, and 3D roughing refuses to generate until you set it. |
| **Ramp angle** | The steepest ramp or helix entry. |

Cutting speed and spindle speed are one value shown two ways, and so are feed per tooth and feed
rate. The plunge, ramp, lead and link feeds are their own values: OxCAM shows each as a percentage of
the feed rate beside it, but never works them out from it.

A turning tool has no spindle speed, feed rate, plunge, ramp, lead or link feed in its preset, since a
lathe turns at constant surface speed. A turning insert has **Lead feed per revolution**; grooving
and parting inserts have **Part-off end feed**, the feed per revolution as the part comes off. A
bar puller has only **Feed onto the bar** and **Pull feed**.

### Depths of cut

**Axial (step down)** is ap, the step down of roughing operations; on a turning tool it is the
**Depth of cut**. **Radial (stepover)** is ae, the stepover of clearing operations. Beside them
the dialog shows ap as a multiple of the diameter and ae as a percentage of it, and **Removal
rate** once both are set. An operation that steps by a depth the preset leaves at **Not set**
refuses to generate until you set it in the preset or on the operation.

Any of these fields takes a formula worked out from the tool's sizes, such as
`#tool_diameter * 0.4` for the stepover: see [Formulas and variables](formulas.md).

### When a value is 0

OxCAM never fills in a speed or feed you left at 0. The presets dialog lists what is missing in
red under the fields, for example "No ramp feed: operations that ramp or helix into material will
not generate." An operation that needs the value refuses to generate, and its message names the
value, the preset and the tool, for example "the toolpath ramps in but the ramp feed of the
cutting preset 'Aluminium roughing' of T1 is 0: set it in the preset or in the operation's speeds
and feeds."

## How an operation gets its tool and preset

An operation's **Cutting** tab picks a **Tool** among the project's tools of the kind the operation
uses, and a **Cutting preset** among that tool's presets. Choosing a tool gives the operation the
tool's first preset.

**Select from library…** at the top of the tool list opens the tool library window on the default
library. Pick a tool, and a preset if you want one other than the first, then **Select**: the
tool is copied into the project with its holder, and the operation uses it. A project that has
that tool already keeps its own copy.

To copy tools without an operation, select them in a library and press **Copy to Project**. On the
**Holders** tab, **Copy to Project** copies holders.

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
speed or feed is made up. A tool of a type OxCAM does not have is left out. Importing the same
file again does not add its tools twice.

The **Import report** window groups its notes: what needs a value before it can be used, what was
left out, what was imported differently from the file, and what is usable with values to check.
Double-click a note, or press **Show Tool**, to go to its tool. **Copy** puts the report on the
clipboard.
