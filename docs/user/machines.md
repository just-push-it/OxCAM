# Machines

A machine in OxCAM is the machine tool a setup runs on: its kinematics, axis travels, spindle and
feed limits, coolants, default post, and optionally its CAD for the simulation and the collision
checks. OxCAM checks every toolpath against it before it posts.

**Libraries > Machine Library** opens the machine library. Your machines are listed on the left;
tick **Show built-ins** to list the ones OxCAM comes with as well, marked *(built-in)*. Under the
list, **Library folder:** shows where your machines are saved, one `.json` file per machine. The
selected machine's fields and a preview of it are beside the list.

Each setup chooses its machine on its page: see [Setups](setups.md#name-model-and-machine).

## Built-in machines

| Machine | Kinematics | Travels (mm) |
|---|---|---|
| Generic 3-axis vertical machining centre | 3-axis mill | X ±400, Y ±250, Z −450 to 0 |
| Generic 4-axis vertical machining centre (rotary table A about X) | 4-axis mill, A about X | X ±400, Y ±250, Z −500 to 0, A continuous |
| Generic 5-axis trunnion machining centre (A tilt, C rotary table) | 5-axis trunnion | X ±300, Y ±250, Z −400 to 0, A ±120°, C continuous |
| Generic 5-axis head-table machining centre (B head, C rotary table) | 5-axis head-table | X ±400, Y ±300, Z −450 to 50, B ±110°, C continuous |
| Generic 2-axis CNC lathe (X radius, Z) | 2-axis lathe | X −5 to 160, Z −600 to 10 |
| Generic CNC lathe with live tooling (X radius, Z, C) | 2-axis lathe, live tools | as above, live tools to 6000 rpm |
| Generic CNC lathe with live tooling and a Y axis (X radius, Y, Z, C) | 2-axis lathe, live tools, Y | as above, Y ±50 |
| Generic CNC lathe with its turret, tailstock and enclosure | 2-axis lathe, turret layout | X −330 to 0, Y ±50, Z −750 to 0 |
| Generic CNC lathe with its turret, a sub-spindle and enclosure | 2-axis lathe, turret layout, sub-spindle | as above, Z2 −1000 to 0 |

The mills run to 12,000 rpm (15,000 on the trunnion and 18,000 on the head-table machine), the
lathes to 4000 rpm. All of them have a 10,000 mm/min max feed. The mills have 54 work offsets and
24 tool pockets (30 and 40 on the 5-axis machines); the lathes have 6 work offsets and 12
stations. A lathe's X is a radius.

Built-in machines are read-only. A setup can use one as it is; to change anything, make your own
from it. They are the `.json` files in the `machines` folder of OxCAM's installed data
(`share/oxcam`, next to `bin`).

## Making your own machine

**New...** asks which built-in machine to start from and saves a copy named *My ...* in your
library. **Duplicate** copies the selected machine: a built-in becomes *My ...*, one of yours
gets *(copy)* after its name. Then edit the fields and press **Save to library**. The button
shows a `*` while there are unsaved changes, and selecting another machine or closing the window
asks **Save the changes to this machine?**

Saving is off while something is wrong, and the window lists the reason: an id that is
not usable or is a built-in's, a machine with no name, a value that cannot work (rotary limits
the wrong way round, a spindle min above the max), an axis not named X, Y, Z, A, B, C, T, W, Z2 or C2. An
id another of your machines has is refused when you save.

**Delete** removes a machine from your library after asking; projects that use it keep their own
copies.

**Import...** reads a machine file (`.json`) into your library. When its id is already taken it
gets a new one. **Export...** writes the selected machine, with its part files in a folder next
to it, to send to another computer.

Each save of a changed machine counts up its revision. A project keeps the copy it was given, and
a setup on an older revision offers **Update** on its page (see
[Setups](setups.md#name-model-and-machine)).

When you open the library with a setup selected (from the setup's **Machine** list, **Manage
machine library...**, or **Machine** on its right-click menu), the setup's machine is selected and
**Use for** *setup name* puts the selected machine on that setup. Using a machine of yours copies
it into the project.

### Machine

- **Id**: lower case letters, digits, `.`, `_` and `-`. Setups refer to the machine by it, so
  don't change it once projects use the machine.
- **Name** and **Vendor**.
- **Units**: **Millimetres (mm)** or **Inches (in)** for this window's fields. Changing it
  converts what the fields show; the machine stays the same.
- **Kinematics**: one of the entries below. A lathe with live tools and a C axis is a 2-axis
  lathe with **Live tooling** ticked.
- **Default post**: the post setups on this machine use unless they choose another. The list has
  **Built-in for its kinematics**, the built-in posts that write for the kinematics, and the
  posts of your post library as **Library:** *name*. **Configure...** sets the option values
  setups on this machine start from; a setup's own values come first. **Use defaults** in that
  window drops the machine's values. See [Post processors](posts/README.md#choosing-a-post).

| Kinematics |
|---|
| **3-axis mill (X Y Z)** |
| **4-axis mill, rotary table A about X** |
| **5-axis trunnion: A tilt, C table** |
| **5-axis trunnion: B tilt, C table** |
| **5-axis head-table: B head, C table** |
| **5-axis head-head: C and B in the head** |
| **2-axis lathe (X Z)** |

**Machine orientation** sets which machine axis points **Up** and which out of the **Front**,
towards the operator. Both start as the kinematics have them. **Isometric view** is the front
corner the isometric view (++alt+7++) looks from, **Front right** or **Front left**; choose the
left when you usually stand at the machine's left, or its 4th axis or tool changer is there. The
views (Top, Front, the view cube) and the simulation follow these: on a horizontal lathe Z lies
across the screen.

### Axes

**Axes** has a row per axis: **Min** and **Max** travel from machine zero, and **Max rate** per
minute. Linear axes are in mm (or inches), rotary axes in degrees. Tick **Continuous** for a rotary
axis that turns without end, such as the built-in 4th axis's A: it has no Min and Max. Machines
saved before this setting with a rotary axis of −9999 to 9999 or wider open with it ticked.
**Add axis** and **Remove axis** change the rows.

For a VMC with a 4th axis, set the kinematics to **4-axis mill, rotary table A about X**. Tick A's
**Continuous** if the rotary turns without end, or give it its limits if it has stops or a cable
that winds up. A trunnion that only tilts ±120° gets A −120 to 120.

The max rates go into the cycle time estimate for rapids.

### Spindle, feeds and tool changer

| Field | What it does |
|---|---|
| **Spindle min**, **Spindle max** | The spindle's speed range in rpm |
| **Max feed** | The fastest feed the machine takes |
| **Rapid** | The rapid rate, for the cycle time estimate where an axis has no max rate. Some roughing strategies also use it to choose between lifting and staying down to the next cut. |
| **Tool capacity** | Pockets in the changer; on a lathe, the turret's stations |
| **Tool change time** | Seconds per tool change, for the cycle time estimate |
| **Work offsets** | How many work offsets the control has: a setup's **Work offset** list stops there |
| **Pivot length** | Head machines: from the head's rotation centre to the spindle gauge line |

### Coolant

Tick the coolants the machine has: **Flood**, **Mist**, **Air blast**, **Through spindle**, **Air
through spindle**, **MQL**, **Vacuum**. An operation can use one of these, or off.

Coolants the machine turns on together go in **Coolant groups**: **Add group**, name it (for
example *Flood + TSC*) and tick its coolants. **Remove group** takes the selected one out. An
operation can only use a combination as one of these groups.

### Lathe turret

On a lathe, **Lathe turret** has:

- **Live tooling**: driven tools in the turret, with the spindle as a C axis. Setups on the machine
  can then drill with a live tool, on or off the spindle's axis.
- **Live tool max**: the fastest a live tool turns, in rpm. A tool set faster is refused.
- **Y axis**: lifts the tool off the spindle's centre, for cross holes that do not pass through
  the part's axis. Ticking it adds a Y row to the axes. Without it those holes are refused.

An XZ+C lathe with live tools and no Y axis is **Live tooling** on, **Y axis** off. It can drill
cross holes through the centre and holes on the face, and refuses a toolpath that goes off the
spindle's centre in Y.

**Simulate the machine** shows the lathe moving in the simulation and checks the turret and every
tool in it against the enclosure, the chuck, the work and the tailstock. It also gives setups on
the machine their **Turret: tools and blocks** section. Ticking it on a machine that has none
fills in the generic lathe's sizes as a place to start. The fields describe the machine in plain
sizes. A part of the machine's CAD can stand in for any of them: set the size here to 0.

**Turret**

| Field | What it is |
|---|---|
| **Stations** | How many stations the turret has, evenly spaced. It is the machine's tool capacity. A tool's number is its station (T0303 for 3), and station 1 works with the turret at 0. |
| **Centre X at home**, **Centre Y**, **Centre Z at home** | Where the turret's centre is with the axes at 0: from the spindle's centre line to the index line, off the plane of the spindle, and from the spindle's nose to the disc's middle |
| **Disc diameter**, **Disc width** | The disc. Diameter 0: a part of the machine's model is the disc. |
| **Reach of a tool across** | From the index line to the tip of a tool lying across the spindle |
| **Pitch of a tool along**, **Reach of a tool along** | For a tool along the spindle: from the index line to its centre line, and from the disc's face to its tip |
| **Block seat from the index line**, **Block seat across**, **Block seat along Z** | Where a tooling block seats on a station. Every station has the same seat, turned about the index line. The preview marks it. |
| **Blocks it takes** | The kinds of tooling block the turret takes, by name, separated by commas (VDI 40, BMT 55, or the maker's own). A setup offers the blocks that mount by one of them. Empty: every block is offered. |
| **Stations that differ** | Rows of station numbers (`2, 4, 6`) and the kinds of block they take, for stations that take other blocks than the rest, such as the milling stations of a turret. **Add stations** and **Remove** change the rows. |
| **Index at home** | The turret goes to machine zero before it indexes, and the simulation checks it there. Off: it indexes where the last operation ended. The post must do the same; the generic lathe posts index where they are. |
| **Clearance** | What the turret and its tools must keep from anything |

**Spindle** (its nose is at Z 0)

| Field | What it is |
|---|---|
| **Headstock diameter**, **Headstock length** | The headstock, behind the nose |
| **Workholding mount** | Where a setup's workholding seats on the spindle: its back this far along Z from the nose |
| **Chuck diameter**, **Chuck length**, **Chuck grip** | The chuck for setups with none of their own: its size in front of the nose and how far the bar goes into it. Toolpaths keep clear of it as they do of a setup's own chuck. |

**Enclosure** is the inside of the enclosure: **X, door side**, **X, back**, **Y, floor**, **Y,
roof**, **Z, headstock end**, **Z, far end**, all 0 for none, and **Wall**, how thick the walls
are drawn.

Tick **Tailstock** if the machine has one. It has **Tailstock front** (its place at home), **Tailstock diameter** and
**Tailstock length**. **Quill takes** names what the quill takes (MT 4, or the maker's own); a
setup offers the centres that fit it, or every centre when it is empty. **Quill travel** is the
quill's stroke: a setup whose quill is out further says so. At 0 it is **Not stated** and nothing
is said.

Tick **Sub-spindle** if the machine has one. It has **Sub-spindle nose** (at Z2 0, facing the main spindle), its diameter and
length, its chuck's diameter, length and grip, and **Z2 while it cuts**. **Sub-spindle lowest
speed** and **Sub-spindle highest speed** are its speed range; with the highest at 0 (**Not
stated**) nothing is checked against it.

Each setup puts blocks and tools on the stations with **Turret setup...**: see
[Turret: tools and blocks](setups.md#turret-tools-and-blocks).

### Turret blocks and tailstock centres

The tooling blocks that go on the stations and the centres for the tailstock's quill are in
**Libraries > Turret Blocks and Tailstock Centres**. The built-in examples (tick **Show
built-ins**) are read-only and their sizes are placeholders: **Duplicate** one to change it.
**Delete** removes one of yours.

**New from STEP...** makes a block or a centre from your model. The STEP file is kept as it is,
so points are picked on its exact faces and edges. Then set:

- **Name**, **Notes** and **Kind**: **Tooling block on a turret station** or **Centre in the
  tailstock's quill**.
- **Mounts by** (for a centre, **Fits a quill taking**): the kind it is, by name, as the
  machine's **Blocks it takes** or **Quill takes** lists it. Case and spacing do not matter. Left
  empty, it fits any machine that does not say what it takes.
- **Turret mount**: where the block seats on a station, and the direction out of the turret. For
  a centre this is **Seat in the quill**, with the direction towards the tip.
- **Tool mount**: a point on the tool's centre line at the block's mouth, at the height of the
  tool's tip, and the direction towards the tip. For a centre this is **Tip**, its point.

For each of the two, press **Pick on the model** and click a flat face, a round face, an edge or
a vertex; **Point** and **Direction** show the result. **Reverse** turns the direction round. The
preview draws the seat in orange and the tool mount or tip in green.

A block also has:

| Field | What it does |
|---|---|
| **Turned on the seat** | Turns the block about its seat, when the points do not say which way is towards the work |
| **Tool sticks out** | How far the tool tip sticks out past the tool mount, unless a setup says otherwise (its **Stickout**) |
| **Tool shank** | **Square**, **Round** or **Square or round**: the shank it holds. A tool with the other kind is reported. |
| **Square shank size**, **Round bore** | With **States its size** ticked, the shank it takes or its bore. A holder of another square size, or a round shank larger than the bore, is reported. |
| **Driven (live) tool holder** | A milling unit that turns its tool. A live tool in a static holder, or a static tool in a driven one, is reported. |

**Show it on a lathe** draws the block on station 1 of the generic lathe's turret with an
example tool, or the centre in the work's centre hole. Turn it off to pick points. **Save to
library** saves the block or centre.

## The machine's CAD

**Import STEP / STL parts...** brings in the machine's CAD as its collision geometry. On a built-in
machine it first offers to duplicate it into your library. Model the machine at machine zero: the
file's origin is the machine's.

The **Import machine parts** window lists every body with its assembly and file. **Merge** makes
**One part per subassembly**, or per subassembly further down in a deeper assembly (or leave
**Each body on its own**), **Merge selected...** names a
group of rows as one part, and bodies unticked under **Import** are left out. STL files carry no
unit, so set the **STL unit** (**Millimetres**, **Inches** or **Metres**).

Each part in **Machine model** has:

- **Carried by**: the base, or the axis that moves it (the table on X and Y, the head on Z, the
  faceplate on A).
- **X**, **Y**, **Z** and **Rot X°**, **Rot Y°**, **Rot Z°**: its place at machine zero. Imported
  assemblies need none.
- **Colour**, and **Triangles**, the size of its mesh.
- **Collides**: checked for collisions in the simulation.
- **Shown** and **Enclosure**: drawn by default, and part of the sheet metal the views' Enclosure
  box hides. Hidden parts are still checked.

**Merge selected** makes one part of the selected ones, for things that move together, and
**Remove selected** takes parts out.

**Mesh tolerance** (0.2 mm) is how close the meshes the views and checks use stay to the STEP
surfaces. Coarser meshes check faster. STEP parts keep their exact geometry, so picks in the
placement view snap to real faces and edges. Parts imported from STL keep their own mesh.

**Kinematic tree** says which axis carries which, its direction (**Dir x**, **Dir y**, **Dir
z**) and, for a rotary axis, a point on its centre line (**Pivot x**, **Pivot y**, **Pivot z**).
An axis that moves the table points the other way: X moving the table is −X. **Default axes**
replaces the axes, spindle and table with a tree that fits the kinematics and keeps the parts;
a lathe needs **Simulate the machine** ticked first. **Add axis** and **Remove axis** change the
rows, and **No model** removes the axes and the parts, so the machine moves by its kinematics
only.

For a rotary axis, select its row and use **Pick axis on a round face...** (the faceplate's rim,
the chuck body) or **Pick 3 rim points...**. **Spindle gauge point** is where the tool holder
seats in the spindle with every axis at 0, and what carries it. **Pick gauge point...** sets it
in two clicks: the nose's bore or taper for the centre line, then the face the holder seats
against.

Under the preview, **Hide selected**, **Isolate selected**, **Show all** and **Enclosure** change
what the preview shows and are not saved; the **Shown** column is what the machine shows by
default. **Motion Preview** moves the axes in the preview only. Turn A to check the faceplate
turns about its own centre, and move Z to check the spindle.

**Boxes and cylinders instead of CAD (optional)** describes a machine without CAD as a few simple
solids. **Add box** adds a box by its min corner (P1) and max corner (P2); **Add cylinder** a
cylinder by its base centre (P1), axis (P2), **Radius** and **Length**. **Carrier** is what it
moves with: the *head* (origin at the spindle gauge point), the *table* (origin at the table
centre, turning with the table's rotary axes) or the *cradle* (turning with the outer table axis
only).

The simulation draws the machine around the work, placed where the setup's placement puts it
(see [Placing the work on the machine](setups.md#placing-the-work-on-the-machine)), and reports
a collision of a part ticked **Collides** with the tool, the holder or the work. Collisions are
reported and the program still posts. See [Simulation](simulation.md).

## What OxCAM checks against the machine

When you post a setup, OxCAM solves each operation's toolpath on the setup's machine. A value the
machine cannot run stops the post. **The program was not posted** lists every problem, each
starting with the operation's name, and says where to change it. OxCAM never lowers a speed or a
feed to fit: you change the value, or the machine's limit.

| Check | Message |
|---|---|
| Axis travel | *motion in X spans 812.000 mm but the axis travel is 800.000 mm* |
| Spindle max | *spindle speed 15000 rpm is above the machine's spindle max 12000 rpm: lower it in the cutting preset or the operation's speeds and feeds, or raise the spindle max in the machine library* |
| Spindle min | *spindle speed ... is below the machine's spindle min ...* |
| Max feed | *cutting feed 12000 mm/min is above the machine's max feed 10000 mm/min: ...*, the same for plunge, ramp, lead-in, lead-out, link, probing and cycle feeds |
| Live tool max | *live tool speed ... is above the machine's live tool max ...* |
| Live tooling | *machine '...' has no live tooling: uncheck the operation's Live tool, or choose a machine with it in the setup* |
| Y axis on a lathe | *the toolpath goes 6.000 mm off the spindle's centre in Y, and machine '...' has no Y axis: ...* |
| Rotary limits | *move 12: the tool axis (...) cannot be reached within the rotary axis limits* |
| Rotary turns | *move 109: A reaches 540°, above the machine's A max 180°: raise it in the machine library, or mark A continuous there if it turns without end* |
| Work offset | *work offset 30: the machine has 24 (machine library: Work offsets)* |

Rapids are not checked against **Max feed**.

A turning operation's **Spindle limit** or **Spindle speed** is checked when it generates: above
the machine's **Spindle max** (on the sub-spindle, its **Sub-spindle highest speed**), the
operation does not generate and the message names both values.

!!! warning "Travel is checked as a span, not as a position"
    The travel check compares how far each operation's toolpath moves along X, Y and Z with the
    axis's travel (max minus min). OxCAM does not know where your work offset is on the machine,
    so it cannot tell that a 300 mm move starting 100 mm from the X+ limit runs into it. Check
    the program's extents against where the part sits on the table before you run it.

The rotary positions are checked against the **Min** and **Max** of each rotary axis that is not
**Continuous**, as the post writes them: a wrapped toolpath that winds A through several turns
reaches several turns' worth of degrees. Where the toolpath fits the limits when it starts a whole
turn earlier or later, it starts there. For a lathe's live tool in polar interpolation, the check
also follows C as the control turns it along each feed and arc. On a continuous axis nothing is
refused. If your rotary has stops, or a cable that stops it after a turn or two, untick it and set
the real limits.
