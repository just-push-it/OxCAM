# Machines

A machine in OxCAM is the machine tool a setup runs on: its kinematics, axis travels, spindle and
feed limits, coolants, default post, and optionally its CAD for the simulation and the collision
checks. OxCAM checks every toolpath against it before it posts.

**Libraries > Machine Library** opens the machine library. Your machines are listed on the left;
tick **Show built-ins** to list the ones OxCAM comes with as well. The folder your machines are
saved in is shown under the list, one `.json` file per machine.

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

The mills run to 12,000 rpm (15,000 and 18,000 on the 5-axis machines), the lathes to 4000 rpm;
all of them have a 10,000 mm/min max feed. A lathe's X is a radius.

Built-in machines are read-only. A setup can use one as it is; to change anything, make your own
from it.

## Making your own machine

**New...** asks which built-in machine to start from and saves a copy named *My ...* in your
library. **Duplicate** copies the selected machine, built-in or yours. Then edit the fields on the
right and **Save to library**. **Delete** removes a machine from your library; projects that use it
keep their own copies.

**Import...** reads a machine file (`.json`) into your library; **Export...** writes the selected
one, with its part files in a folder next to it, to send to another computer.

Each save of a changed machine counts up its revision. A project keeps the copy it was given, and
a setup on an older revision offers **Update** on its page (see [Setups](setups.md)).

When you open the library with a setup selected (from the setup's **Machine** list, **Manage
machine library...**, or **Machine** on its right-click menu), **Use for** *setup name* puts the
selected machine on that setup.

### Machine

- **Id**: lower case letters, digits, `.`, `_` and `-`. Setups refer to the machine by it, so
  don't change it once projects use the machine.
- **Name** and **Vendor**.
- **Units**: millimetres or inches for this window's fields. Changing it converts what the fields
  show; the machine stays the same.
- **Kinematics**: **3-axis mill (X Y Z)**, **4-axis mill, rotary table A about X**, three 5-axis
  types, or **2-axis lathe (X Z)**. A lathe with live tools and a C axis is a 2-axis lathe with
  **Live tooling** ticked.
- **Default post**: the post setups on this machine use unless they choose another, and
  **Configure...** for the option values they start from. See
  [Post processors](posts/README.md#choosing-a-post).

**Machine orientation** sets which machine axis points **Up** and which out of the **Front**, and
which front corner the **Isometric view** looks from. The views (Top, Front, the view cube) and the
simulation follow it: on a horizontal lathe Z lies across the screen.

### Axes

**Axes** has a row per axis: **Min** and **Max** travel from machine zero, and **Max rate** per
minute. Linear axes are in mm (or inches), rotary axes in degrees. Tick **Continuous** for a rotary
axis that turns without end, such as the built-in 4th axis's A: it has no Min and Max. Machines
saved before this setting with a rotary axis of −9999 to 9999 or wider open with it ticked.

For a VMC with a 4th axis, set the kinematics to **4-axis mill, rotary table A about X**. Tick A's
**Continuous** if the rotary turns without end, or give it its limits if it has stops or a cable
that winds up. A trunnion that only tilts ±120° gets A −120 to 120.

The max rates go into the cycle time estimate for rapids.

### Spindle, feeds and tool changer

| Field | What it does |
|---|---|
| **Spindle min**, **Spindle max** | The spindle's speed range in rpm |
| **Max feed** | The fastest feed the machine takes |
| **Rapid** | The rapid rate, for the cycle time estimate where an axis has no max rate |
| **Tool capacity** | Pockets in the changer; on a lathe, the turret's stations |
| **Tool change time** | Seconds per tool change, for the cycle time estimate |
| **Work offsets** | How many work offsets the control has: a setup's **Work offset** list stops there |
| **Pivot length** | Head machines: from the head's rotation centre to the spindle gauge line |

### Coolant

Tick the coolants the machine has: **Flood**, **Mist**, **Air blast**, **Through spindle**, **Air
through spindle**, **MQL**, **Vacuum**. An operation can use one of these, or off.

Coolants the machine turns on together go in **Coolant groups**: **Add group**, name it (for
example *Flood + TSC*) and tick its coolants. An operation can only use a combination as one of
these groups.

### Lathe turret

On a lathe, **Lathe turret** has:

- **Live tooling**: driven tools in the turret, with the spindle as a C axis. Setups on the machine
  can then drill with a live tool, on or off the spindle's axis.
- **Live tool max**: the fastest a live tool turns, in rpm.
- **Y axis**: lifts the tool off the spindle's centre, for cross holes that do not pass through
  the part's axis. Ticking it adds a Y row to the axes. Without it those holes are refused.

An XZ+C lathe with live tools and no Y axis is **Live tooling** on, **Y axis** off. It can drill
cross holes through the centre and holes on the face, and refuses a toolpath that goes off the
spindle's centre in Y.

**Simulate the machine** shows the lathe moving in the simulation and checks the turret and every
tool in it against the enclosure, the chuck, the work and the tailstock. Its fields describe the
machine in plain sizes:

- **Turret**: **Stations** (the tool capacity: a tool's number is its station, T0303 for 3), where
  the turret's centre is at home, the disc, where a tool lying across or along the spindle reaches,
  where blocks seat, **Blocks it takes** and **Stations that differ**, **Index at home** (the
  turret goes to machine zero before it indexes, and the post must do the same) and a
  **Clearance** it keeps from everything.
- **Spindle**: the headstock, **Workholding mount** (where a setup's chuck seats), and the chuck
  for setups with none of their own.
- **Enclosure**: its inside walls, all 0 for none.
- **Tailstock** and **Quill takes**, **Quill travel**; **Sub-spindle** with its sizes and speeds.

A part of the machine's CAD can stand in for any of these: set the size here to 0.

The tooling blocks that go on the stations and the centres for the tailstock's quill are in
**Libraries > Turret Blocks and Tailstock Centres**: **New from STEP...** makes one from your
model, where you pick its **Turret mount** and **Tool mount** (or the centre's seat and tip). Each
setup then puts blocks and tools on the stations with **Turret setup...** (see [Setups](setups.md)).

## The machine's CAD

**Import STEP / STL parts...** brings in the machine's CAD as its collision geometry. On a built-in
machine it first offers to duplicate it into your library. Model the machine at machine zero: the
file's origin is the machine's.

The **Import machine parts** window lists every body. **Merge** makes one part per subassembly (or
leave **Each body on its own**), **Merge selected...** names a group of rows as one part, and
unticked bodies are left out. STL files carry no unit, so set the **STL unit**.

Each part in **Machine model** has:

- **Carried by**: the base, or the axis that moves it (the table on X and Y, the head on Z, the
  faceplate on A).
- **X**, **Y**, **Z** and **Rot X°**, **Rot Y°**, **Rot Z°**: its place at machine zero. Imported
  assemblies need none.
- **Collides**: checked for collisions in the simulation.
- **Shown** and **Enclosure**: drawn by default, and part of the sheet metal the views' Enclosure
  box hides. Hidden parts are still checked.

**Mesh tolerance** (0.2 mm) is how close the meshes the views and checks use stay to the STEP
surfaces. STEP parts keep their exact geometry, so picks in the placement view snap to real faces
and edges.

**Kinematic tree** says which axis carries which, its direction and, for a rotary axis, a point on
its centre line (**Pivot**). An axis that moves the table points the other way: X moving the
table is −X. **Default axes** sets up a tree for the kinematics. For a rotary axis, select its row
and use **Pick axis on a round face...** (the faceplate's rim, the chuck body) or **Pick 3 rim
points...**. For the spindle, **Pick gauge point...**: click the nose's bore or taper, then the face
the holder seats against.

**Motion Preview** moves the axes in the preview only. Turn A to check the faceplate turns about
its own centre, and move Z to check the spindle.

**Boxes and cylinders instead of CAD (optional)** describes a machine without CAD as a few simple
solids carried by the head, the table or the cradle.

The simulation draws the machine around the work, placed where the setup's placement puts it,
and reports a collision of a part ticked **Collides** with the tool, the holder or the work.
Collisions are reported, not avoided: the program still posts. See
[Simulation](simulation.md).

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

!!! warning "Travel is checked as a span, not as a position"
    The travel check compares how far each operation's toolpath moves along X, Y and Z with the
    axis's travel (max minus min). OxCAM does not know where your work offset is on the machine,
    so it cannot tell that a 300 mm move starting 100 mm from the X+ limit runs into it. Check
    the program's extents against where the part sits on the table before you run it.

The rotary positions are checked against the **Min** and **Max** of each rotary axis that is not
**Continuous**, as the post writes them: a wrapped toolpath that winds A through several turns
reaches several turns' worth of degrees. Where the toolpath fits the limits when it starts a whole
turn earlier or later, it starts there. With a lathe's live tool in polar interpolation, the
check follows C as the control turns it along each feed and arc, not only where the program
sets it. On a continuous axis nothing is refused; untick it and set the real limits if your
rotary has stops, or a cable that stops it after a turn or two.
