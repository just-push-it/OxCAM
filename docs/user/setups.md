# Setups

A setup is one clamping of the part on one machine: the machine, the stock, what holds it, the
work coordinate system (WCS) the program is written in, and the operations cut in that clamping.
Each setup posts as one program. Turn the part over in the vise, or turn it round in the chuck,
and that is a second setup.

**Setup > Add Setup** adds one for the model selected in the project tree (right-click a model,
**Add Setup for This Model**, does the same). With no model selected it takes the project's first
model. Select the setup in the tree to show its page in the property panel.

The page starts with the setup's own fields, then **Stock**, **Workholding** and **WCS**, open.
The rest (**Fixtures**, **Post**, and on a lathe **Tailstock and supports** and **Turret: tools
and blocks**) are folded away; click a heading to open it. A numeric field takes a formula,
such as `#part_size_z + 2` for the stock's height: see [Formulas and variables](formulas.md).

![A setup's page: stock offset 1 mm from the part, no workholding, G54](images/setup-page.png){ width="354" }

## Name, model and machine

**Name** is what the project tree shows. New setups are numbered Setup 1, Setup 2 and so on.

**Model** is the part this setup machines. A model used as stock is not offered: it is what the
part is cut from, see [Stock and workholding](stock-and-workholding.md).

**Machine** lists, under headings:

- **In this project**: the machines the project carries. A project keeps its own copy of every
  machine its setups use, so it opens and posts the same on any computer.
- **In your library**: the machines in your machine library that the project does not have yet.
  Choosing one copies it into the project.
- **Manage machine library...** opens **Libraries > Machine Library**, where the built-in
  machines are (tick **Show built-ins**) and **Use for** *setup name* puts the selected machine on
  this setup. See [Machines](machines.md).

A new project's first setup is on the built-in **Generic 3-axis vertical machining centre**,
shown as *(built-in)* in the list until you choose another.

When your library has a newer revision of the machine the project carries, the page says so in
orange beside an **Update** button. **Update** replaces the project's copy for every setup on that
machine; **Edit > Undo** puts it back. Until you press it the project keeps its own copy, so an
edit in the library never changes an existing job.

A setup whose machine is neither built in nor in the project shows **Not found:** with the
machine's id, and nothing on it posts until you choose one.

### Mill or lathe

The machine decides what kind of setup it is. On a lathe setup:

- the WCS Z is the spindle axis, and the stock lies along it;
- **Turret** shows, read-only, what the machine's turret can do, for example *Live tooling up to
  6000 rpm, C axis, no Y axis*. A hole operation with **Live tool** checked needs live tooling, and
  a cross hole that does not pass through the part's axis needs a Y axis;
- **Tailstock and supports** and, on a machine with a turret layout, **Turret: tools and blocks**
  are added;
- there is no **Placement** and no pattern folders.

On a mill setup, **Placement** has the **Place on machine...** button (below).

## Stock and workholding

The **Stock** section sets what the part is cut from and how the part lies in it (**Part in the
stock**, **Stock axes**). The **Workholding** section's **Set up...** chooses the vise, chuck or
fixture plate and its jaws. Both are on their own page:
[Stock and workholding](stock-and-workholding.md).

**Fixtures** lists the project's other models with a check box each. A checked model (a clamp, a
sub-plate, a tombstone you imported with **Import Fixture** on the setup's right-click menu) is
kept clear of by this setup's toolpaths: the tool, its shank and its holder. **Clearance** is how
close they may come, 1 mm by default.

## The WCS

The WCS is where the program's X0 Y0 Z0 is and which way its axes point. On the machine it is the
work offset you touch off. The WCS turns and moves on its own: changing it moves neither the part,
the stock, the workholding nor where the work sits on the machine.

### Work offset

**Work offset** is the offset the program calls for this setup. Its first list is the post's
ranges (for the generic Fanuc mill post **Standard**, G54 to G59, and **Extended**, G54.1 P1 and
up), cut at the number the machine has (**Work offsets** in the machine library). The field next
to it shows the code as the post writes it: `G55`, `G154 P12`.

New setups take the next offset: Setup 1 is G54, Setup 2 is G55. The project tree shows each
setup's work offset beside its name.

A number the post does not write, or one beyond the machine's count, shows in red under the
field, and posting is refused with the operation's name and the offset until you change it.

### WCS axes

**Orientation** sets which way the axes point:

- **Stock axes** (on a lathe, **Part axes**): along the stock's axes, which are the part's as
  modelled unless you turned the part in its stock.
- **X and Z from picks** or **Y and Z from picks**: press **Pick** beside **Z from**, then click a
  face or an edge of the part or a fixture in the 3D view. A flat face gives its normal, a round
  face its axis, a straight or circular edge its direction. Do the same for **X from** (or **Y
  from**); it is squared to Z. **Flip** runs an axis the other way.

Use picks when the part is modelled at an angle to how it sits on the machine, for example a
bracket drawn in an assembly, or to run X along the long side of a part modelled the other way
round.

### WCS origin

**Origin from** is what the origin is measured from:

| Origin from | What you set |
|---|---|
| **Stock box** | **Box point**, one of nine buttons seen from above (corners, edge middles, centre), and **Box level** (**Top**, **Middle**, **Bottom**) |
| **Part box** | The same, on the part's box |
| **Fixture box** | The same, on the box of the fixture models and the workholding |
| **Picked point** | **Point**: press **Pick** and click a circular edge (its centre), a face (its centre; a round face, its axis) or a corner, on the part or a fixture |

**Offset X**, **Offset Y** and **Offset Z** move the origin from that point along the WCS axes.

A new setup starts at the stock box's top front left corner, the usual touch-off for a block in a
vise. Top centre of the stock suits a part you will find with an edge finder on both sides; a
picked bore centre suits a casting located off a cored hole.

The origin stays on its reference: change the stock size, or move the vise, and the origin moves
with the box it was measured from. When it cannot be found (no stock, a pick that is gone from the
model), the reason shows in red under the fields.

On a lathe **Top** is the +Z end of the box: the part's face end when Z points away from the
chuck.

## Placing the work on the machine

A mill setup's **Placement** says where the work sits on the machine: on the table, on a
zero-point plate, on the 4th axis's chuck or faceplate. The simulation draws the machine around
the work from it, the machine collision checks use it, and on a machine with rotary axes the
rotary positions are worked out from where the WCS sits relative to them.

Without a placement of its own the setup has the default: the part's origin at the table centre,
upright, on what the table chain ends with.

**Place on machine...** shows the machine at machine zero in the 3D view with the work on it, and
replaces the property panel with the placement fields. While it is open the project tree is off,
and **Edit > Undo** steps back through your placement changes.

1. Choose the **Mounting point**, the point of the work that goes where you click: **WCS origin**,
   **Workholding mounting datum**, **Selected point** (press **Pick** and click the work),
   **Workholding box point**, **Stock box point** or **Part box point**. A box point takes a
   **Box level** and one of the nine buttons, or **Pick** to click one of the points drawn on the
   box.
2. Click the machine where it goes. A flat face mounts it at the face's centre, or where the
   rotary axis that turns the face meets it (a rotary table's top, a faceplate), and seats the
   work on the face. A circle or an arc mounts it at its centre; a round face on its axis; a corner
   or an edge at that point. **Mounted on** says what you clicked, and *(turns with the A axis)*
   when a rotary axis carries it.
3. Adjust with **Offset** X, Y, Z along the machine's axes and **Rotation** X, Y, Z about the
   work's own axes (Z spins it on the face it sits on), or drag the arrows and rings of the
   **Drag handle**.
4. **Done** keeps it as one undo step. **Cancel** leaves it as it was. **Default** goes back to the
   default placement.

On a 4th-axis mill, mount the vise or the chuck on the A axis's faceplate so the work turns with
A. A placement on something the work cannot sit on (the spindle side of the machine, or a part of
the base a moving table leaves behind) shows in red on the setup page, and the setup does not
post until it is fixed.

Lathe setups have no **Place on machine...**: the work is in the chuck. **Work along the
spindle**, in **Turret: tools and blocks**, moves it along Z from where the chuck holds it.

## Lathe setups: tailstock and turret

**Tailstock and supports** adds a **Tailstock** (a centre on the spindle axis, with **Centre
fitted**, **Centre's point at Z** in the setup's WCS and the quill's size) and a **Steady rest**
(**At Z**, **Width**, **Grips**). Both are drawn, simulated and kept clear of like a fixture. The
centres come from **Libraries > Turret Blocks and Tailstock Centres**.

**Turret: tools and blocks** appears when the machine has a turret layout (**Simulate the
machine** in the machine library). It lists what is on each station, and **Turret setup...**
opens a window beside a preview of the turret where you choose each station's block, its tool and
the tool's stickout. Choosing a tool for a station gives it that station's number everywhere in
the project. **Put another tool in the turret...** adds a tool none of this setup's operations
uses, such as a long boring bar, so it is drawn and checked for collisions as the turret indexes.

## Post

**Post** is the post processor this setup is posted with. Leave it on the machine's default post,
or choose another or **Add a post file...**. **Configure...** opens the post's options for this
setup. How the post is chosen, and where the copies live, is in
[Post processors](posts/README.md#choosing-a-post).

## Pattern folders

On a mill, a pattern folder machines its operations at every place of a linear or circular
pattern, as a CAD pattern copies a feature: four pockets on a bolt circle, a row of six slots, a
flat every 90° round a shaft on the 4th axis. Each operation is generated once; the other places
are copies of its toolpath, with the same tool, speeds and feeds.

Right-click the setup and choose **New Pattern Folder**, or select operations and choose **Group
in Pattern**. **Make Pattern** on a folder's menu turns a plain folder into one, **Make Plain
Folder** back.

The folder's page sets the **Pattern**:

- **Type**: **Linear** or **Circular** (**None (a plain folder)** turns it off).
- Linear: **Along** the setup's **X**, **Y**, **Z** or a **Picked** straight edge or flat face
  (with **Flip**), a **Count** that includes the first, and a **Spacing** that is **Between
  neighbours** or **First to last**. **Second direction (a grid)** adds a second one.
- Circular: **About** the **Setup Z** through **Centre X** and **Centre Y**, the **4th axis (A)**
  (each place indexed on A), or a **Picked** round face or circular edge; a **Count**; and the
  angle, which with **Equal spacing** is the **Total angle** shared out (360° all round), else the
  **Angle between**. **Direction** is **Anticlockwise** or **Clockwise**, seen from the axis's
  positive end.
- **Skip**: instance numbers not to machine, such as `3, 5`. Instance 1 is the operations as they
  are and is always machined.
- **Order**: **By operation** runs each operation at every place before the next operation (fewer
  tool changes); **By instance** runs all the operations at one place before the next.

## Several setups

A project holds as many setups as the part needs. They run in the order of the project tree; drag
a setup to move it. **Duplicate** on a setup's right-click menu copies it with its operations.

A setup you add after the first carries on from the one before it:

- the same machine;
- **Shape** **From earlier setup**, with that setup as its **Source setup**, so its stock is the
  part as the earlier setup left it, cuts and all;
- the next work offset.

The **Workholding: same as source setup** check box under the stock keeps the earlier setup's
workholding and fixtures exactly where they closed, for a second program on the same clamping: a
second work offset, another post, or the same vise moved onto the 4th axis.

### Turning the part over on a mill

For the second side of a part milled in a vise:

1. **Setup > Add Setup**. The new setup's stock is what Setup 1 left.
2. Under **Stock**, **Part in the stock**, set **Stock axes** to **X and Z from picks**. Pick the
   face that faces up for this side for **Z from**, and an edge or face along the part's length
   for **X from**. Tick **Flip** on an axis that points the wrong way. The part turns over inside
   its stock and workholding; the stock and the vise stay where they are on the machine.
3. The WCS follows the stock axes, so check the **WCS origin** (top front left of the stock box by
   default) and the work offset (G55).

### Turning the part round on a lathe

For the second end of a turned part:

1. **Setup > Add Setup**. Its stock is the bar as Setup 1 left it.
2. Under **WCS**, set **Orientation** to **X and Z from picks** and pick an end face or the
   turned diameter for **Z from**. Tick **Flip** if Z points the same way as in Setup 1: it must
   point the other way along the spindle axis.
3. Set the origin on the new face end (**Box level** **Top**).

Both setups' Z axes must lie on one line, the spindle axis: the stock is carried over the same
way round, or mirrored when flipped. A Z off that line is refused when the toolpaths are
generated. So is stock carried from a setup that is not on a lathe (a flat milled on the bar is
not a turned profile): turn that setup from a bar or tube instead. The chuck closes on the
diameter it holds, so the jaws of a flipped part grip the turned diameter.
