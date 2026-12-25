# Setups

A setup is one clamping of the part on one machine: the machine, the stock, what holds it, the
work coordinate system (WCS) the program is written in, and the operations cut in that clamping.
Each setup posts as one program. Turn the part over in the vise, or turn it round in the chuck,
and that is a second setup.

## Adding a setup

**Setup > Add Setup** adds a setup for the model selected in the project tree. With no model
selected it takes the project's first model. The same command is on the right-click menu of the
project and of the **Setups** line, and a model's right-click menu has **Add Setup for This
Model**. Adding an operation to a project that has no setup adds one first.

The first setup of a project starts like this:

| Field | Starts as |
|---|---|
| **Name** | Setup 1 |
| **Machine** | The built-in **Generic 3-axis vertical machining centre** |
| **Stock** | As described in [Stock and workholding](stock-and-workholding.md) |
| **Work offset** | The first one the post writes (G54 with the built-in posts) |
| **Orientation** | **Stock axes** |
| **Origin from** | **Stock box**, top front left corner. On a lathe: **Part box**, top centre; **Stock box**, top centre without a part |

A setup added after it carries on from the last setup in the tree: see
[Several setups](#several-setups).

Select the setup in the tree to show its page in the property panel. In the tree, a setup's line
shows its name, the estimated run time of its operations once they have toolpaths, and its work
offset in the **Details** column. While the in-process stock of its operations is worked out the
line also counts how many are ready, such as *· stock 5/14*.

## The setup page

The page starts with the setup's own fields: **Name**, **Model**, **Machine**, and **Placement**
on a mill or **Turret** on a lathe. Sections follow. **Stock**, **Workholding** and **WCS** are
open. **Tailstock and supports** and **Turret: tools and blocks** (lathes only), **Fixtures** and
**Post** are folded away; click a heading to open or close it. The **Fixtures** heading shows
how many are ticked, for example **Fixtures (2)**.

A number field takes a formula, such as `#part_size_z + 2` for the stock's height: the stock's
sizes, offsets and position, the WCS offsets, the fixture **Clearance**, the lathe supports, the
turret's stickouts and tips, and a pattern's counts, spacings, centre and angle. See
[Formulas and variables](formulas.md).

![A setup's page: stock offset 1 mm from the part, no workholding, G54](images/setup-page.png){ width="354" }

A problem with the setup shows in red under the field it belongs to: a machine that is not
found, a placement the machine cannot take, a work offset the post does not write, an origin
that cannot be found, a post that does not load.

## Name, model and machine

**Name** is what the project tree shows. New setups are numbered Setup 1, Setup 2 and so on. You
can also rename a setup in the tree with **Rename** (++f2++).

**Model** is the part this setup machines, or **(none)**. A model used as stock is not offered:
it is what the part is cut from, see [Stock and workholding](stock-and-workholding.md).

**Machine** lists, under headings:

- **In this project**: the machines the project carries. A project keeps its own copy of every
  machine its setups use, so it opens and posts the same on any computer.
- **In your library**: the machines in your machine library that the project does not have yet.
  Choosing one copies it into the project.
- **Manage machine library...** opens **Libraries > Machine Library**, where the built-in
  machines are (tick **Show built-ins**) and **Use for** *setup name* puts the selected machine on
  this setup. **Machine** on the setup's right-click menu opens the same window. See
  [Machines](machines.md).

A setup on a built-in machine shows it first in the list, marked *(built-in)*, until you choose
another. Point at a machine in the list to see its id and kinematics.

When your library has a newer revision of the machine the project carries, the page says so in
orange beside an **Update** button, with both revision numbers. **Update** replaces the project's
copy for every setup on that machine; **Edit > Undo** puts it back. Until you press it the
project keeps its own copy, so an edit in the library never changes an existing job. The same
line appears when the library's file was changed outside OxCAM without a new revision number.

A setup whose machine is neither built in nor in the project shows **Not found:** with the
machine's id. Nothing stands in for the missing machine: the setup does not post, and **Place on
machine...** is not offered, until you choose one.

### Mill or lathe

The machine decides what kind of setup it is. On a lathe setup:

- the WCS Z is the spindle axis, and the stock lies along it;
- **Turret** shows, read-only, what the machine's turret can do, for example *Live tooling up to
  6000 rpm, C axis, no Y axis*. A hole operation with **Live tool** checked needs live tooling, and
  a cross hole that does not pass through the part's axis needs a Y axis;
- **Tailstock and supports** and, on a machine with a turret layout, **Turret: tools and blocks**
  are added;
- there is no **Placement**, and no pattern folders.

On a mill setup, **Placement** has the **Place on machine...** button: see
[Placing the work on the machine](#placing-the-work-on-the-machine).

Changing the machine keeps the setup's operations.

## Stock and workholding

The **Stock** section sets what the part is cut from and how the part lies in it (**Part in the
stock**, **Stock axes**). The **Workholding** section's **Set up...** chooses the vise, chuck or
fixture plate and its jaws. Both are on their own page:
[Stock and workholding](stock-and-workholding.md). **Workholding** on the setup's right-click
menu opens **Libraries > Workholding Library**.

**Fixtures** lists the project's other models with a check box each. A checked model (a clamp, a
sub-plate, a tombstone you imported with **Import Fixture** on the setup's right-click menu) is
kept clear of by this setup's toolpaths: the tool, its shank and its holder. **Clearance** is how
close they may come, 1 mm by default. See
[Fixtures](stock-and-workholding.md#fixtures).

When the setup keeps an earlier setup's workholding (**Workholding: same as source setup**, under
**Stock**), the **Fixtures** section says **From setup** with that setup's name and its check
boxes are greyed: the fixtures are the earlier setup's.

## The WCS

The WCS is where the program's X0 Y0 Z0 is and which way its axes point. On the machine it is the
work offset you touch off. The WCS turns and moves by itself: changing it leaves the part, the
stock, the workholding and the work's place on the machine where they are.

### Work offset

**Work offset** is the offset the program calls for this setup. Its first list is the post's
ranges (for the generic Fanuc mill post **Standard**, G54 to G59, and **Extended**, G54.1 P1 and
up), cut at the number the machine has (**Work offsets** in the machine library). Point at a
range to see its first and last code. The field next to it shows the code as the post writes it,
such as `G55` or `G154 P12`, and steps through the range.

New setups take the next offset: Setup 1 is G54, Setup 2 is G55. A duplicated setup keeps the
offset of the one it was copied from, so change it if both run in one session on the machine.

Two messages can show in red under the field:

- **Work offset** *n* **is not one the post writes: choose a range**, when you changed to a post
  with other ranges.
- **Beyond the machine's** *n* **work offsets (machine library: Work offsets)**.

In both cases posting is refused, with the operation's name and the offset, until you change it.
How posts declare their offsets is in [Work offsets](posts/README.md#work-offsets).

An operation with an orientation of its own (indexed work) can be posted on another work offset
than its setup's: see [Multi-axis and rotary work](operations/multi-axis.md).

### WCS axes

**Orientation** sets which way the axes point:

- **Stock axes** (on a lathe, **Part axes**): along the stock's axes, which are the part's as
  modelled unless you turned the part in its stock.
- **X and Z from picks** or **Y and Z from picks**: press **Pick** beside **Z from**, then click a
  face or an edge of the part or a fixture in the 3D view. A flat face gives its normal, a round
  face its axis, a straight or circular edge its direction. Do the same for **X from** (or **Y
  from**); it is squared to Z. What you picked is named beside the button. **Flip** runs an axis
  the other way; without a pick, the axis keeps its line and only its direction reverses.

Use picks when the part is modelled at an angle to how it sits on the machine, for example a
bracket drawn in an assembly, or to run X along the long side of a part modelled the other way
round.

To turn the part itself, for a second side, use **Stock axes** under **Stock** (see
[Turning the part over on a mill](#turning-the-part-over-on-a-mill)). The WCS **Orientation**
only changes which way the program's axes point.

### WCS origin

**Origin from** is what the origin is measured from:

| Origin from | What you set |
|---|---|
| **Stock box** | **Box point**, one of nine buttons seen from above (corners, edge middles, centre), and **Box level** (**Top**, **Middle**, **Bottom**) |
| **Part box** | The same, on the part's box |
| **Fixture box** | The same, on the box of the fixture models and the workholding |
| **Picked point** | **Point**: press **Pick** and click a circular edge (its centre), a face (its centre; a round face, its axis) or a corner, on the part or a fixture |

The nine buttons are laid out as the box looks from above: the left column is the WCS X− side,
the bottom row the front (Y−). The chosen point is named beside them, for example *Front left,
seen from above*.

**Offset X**, **Offset Y** and **Offset Z** move the origin from that point along the WCS axes.
Use them for a touch-off that is a known distance from a reference, such as 2 mm below the top of
sawn stock.

A new setup starts at the stock box's top front left corner, the usual touch-off for a block in a
vise. Top centre of the stock suits a part you will find with an edge finder on both sides; a
picked bore centre suits a casting located off a cored hole.

On a lathe a new setup starts at the top centre of the part box instead: on the spindle axis, at
the part's front face, where turning needs it. A setup without a part uses the stock box's top
centre. When you change a setup's machine from a mill to a lathe or back, an origin still at the
old machine's starting point moves to the new one's; an origin you set yourself stays where it
is. On a lathe, turning and live tool operations are refused while the origin is off the bar's
axis: the post writes X as a diameter about it, so a hole would be drilled at the wrong radius.

The origin stays on its reference: change the stock size, or move the vise, and the origin moves
with the box it was measured from. When it cannot be found (no stock, a pick that is gone from the
model), the reason shows in red under the fields.

On a lathe **Top** is the +Z end of the box: the part's face end when Z points away from the
chuck.

### Projects from an earlier version

A setup saved before origins were kept on a reference shows **As set (earlier version)** in
**Origin from**, with **Origin X (part frame)**, **Origin Y (part frame)** and **Origin Z (part
frame)** to type. **Orientation** can show **As set (earlier version)** in the same way. Choose
one of the other entries to put it on a reference; the old entry is then no longer offered.

## Placing the work on the machine

A mill setup's **Placement** says where the work sits on the machine: on the table, on a
zero-point plate, on the 4th axis's chuck or faceplate. The simulation draws the machine around
the work from it, the machine collision checks use it, and on a machine with rotary axes the
rotary positions are worked out from where the WCS sits relative to them.

A setup that has no placement yet has the default: the part's origin at the table centre,
upright, on what the table chain ends with.

**Place on machine...** shows the machine at machine zero in the 3D view with the work on it, and
replaces the property panel with the placement fields under the title **Place** *setup* **on**
*machine*. While it is open the project tree is off, and **Edit > Undo** steps back through your
placement changes. A line under the title says what the next click does.

1. Choose the **Mounting point**, the point of the work that goes where you click:

    | Mounting point | The point |
    |---|---|
    | **WCS origin** | The setup's WCS origin |
    | **Workholding mounting datum** | The datum of the setup's workholding (offered when the setup has one) |
    | **Selected point** | Press **Pick**: the machine is hidden, and you click a circular edge (its centre), a face (its centre) or a corner of the work |
    | **Workholding box point** | A point of the box of the workholding and fixtures (offered when the setup has either) |
    | **Stock box point** | A point of the stock's box |
    | **Part box point** | A point of the part's box (offered when the setup has a model) |

    A box point takes a **Box level** (**Top**, **Middle**, **Bottom**) and one of the nine
    buttons, or **Pick** to hide the machine and click one of the points drawn on the box.

2. Click the machine where it goes. A flat face mounts it at the face's centre, or where the
   rotary axis that turns the face meets it (a rotary table's top, a faceplate), and seats the
   work on the face. A circle or an arc mounts it at its centre; a round face on its axis; a corner
   or an edge at that point. **Mounted on** says what you clicked, and *(turns with the A axis)*
   when a rotary axis carries it.
3. Adjust with **Offset** X, Y, Z along the machine's axes and **Rotation** X, Y, Z about the
   work's own axes (Z spins it on the face it sits on). With **Drag handle** ticked you can
   also drag the arrows to move the work and the rings to turn it; the fields follow.
4. **Done** keeps it as one undo step. **Cancel** leaves it as it was. **Default** goes back to the
   default placement.

**Show the stock** draws the stock on the work. **Frame the work** and **Frame all** fit the view
to the work or to the whole machine.

On a 4th-axis mill, mount the vise or the chuck on the A axis's faceplate so the work turns with
A. A placement on something the work cannot sit on (the spindle side of the machine, or a part of
the base a moving table leaves behind) shows in red in the placement panel and on the setup page,
and the setup does not post until it is fixed.

The placement moves the work on the machine only. The part, the stock, the workholding and the
WCS keep their places relative to each other.

Lathe setups have no **Place on machine...**: the work is in the chuck. **Work along the
spindle**, in **Turret: tools and blocks**, moves it along Z from where the chuck holds it.

## Lathe setups: tailstock and turret

### Tailstock and supports

**Tailstock** adds a centre on the spindle axis and **Steady rest** jaws around the work. Both
are drawn, simulated and kept clear of like a fixture. Their fields (**Centre fitted**,
**Centre's point at Z**, the quill's sizes, **At Z**, **Width**, **Grips**, **Outer diameter**)
are described under
[Tailstock and steady rest](stock-and-workholding.md#tailstock-and-steady-rest).

The tailstock stays in for the whole setup. To face and centre drill first, do that in a setup
before it and continue that setup's stock here.

### Turret: tools and blocks

This section appears when the machine has a turret layout (**Simulate the machine** in the
machine library, see [Lathe turret](machines.md#lathe-turret)). On the setup page it lists each
station that has something on it, as *station: block, tool*, or says **Nothing on the stations
yet.** Problems with the turret's load show in red under the list.

**Turret setup...** opens the **Turret setup** window: the same fields beside a preview of the
machine with every block and tool where the simulation puts them. Click a station's number to
turn that station to the work in the preview.

Each station has a row:

- **Block on it** is the tooling block on the station, from the blocks the project carries or,
  under **In your library**, from
  [your library](machines.md#turret-blocks-and-tailstock-centres). Only blocks that fit the
  station are offered; the list says how many more do not fit. **(no block)** leaves the tool
  where the machine's turret has such a tool. **Manage blocks...** opens the library.
- **Tool in it** is the tool on the station, from the project's tools. Choosing one gives it the
  station's number everywhere in the project; a tool that had that number takes the chosen tool's
  old one. With a block on the station, the list offers the tools of its kind: live tools for a
  driven holder, static tools for a static one. **(no tool)** takes out a tool that none of the
  setup's operations uses, marked *(not used here)*; a tool an operation uses can only go to
  another station.

A tool on a station has a second line. In a block it is **Stickout**, how far the tool tip
sticks out past the block's tool mount, with the resulting **Tip** position shown beside it. With
no block it is **Across** or **Along** (a shank across the spindle, or a bar or drill along it)
and the tip's two distances from the turret's centre: towards the spindle, and along Z (negative
is towards the chuck). **Reset** puts a tool back where the machine's turret or its block has
it.

Under the stations:

- **Put another tool in the turret...** adds a tool none of this setup's operations uses, such as
  a long boring bar or a drill, so it is drawn and checked for collisions as the turret moves and
  indexes.
- **Spindle** (on a machine with a sub-spindle) is **Main spindle** or **Sub-spindle**: which one
  holds the work. On the sub-spindle the setup's Z runs towards the main spindle, so set its WCS
  turned round. The setup is simulated and checked. A post that does not write a sub-spindle's
  work refuses it. See [Sub-spindle transfer](operations/turning.md#sub-spindle-transfer).
- **Work along the spindle** moves the work along Z from where its chuck holds it.

## Post

**Post** is the post processor this setup is posted with. The list has **Machine default:** with
the post's name first, then the posts that write for the machine's kinematics under **Built in**,
**In this project** and **In your library**, and **Add a post file...**, which reads a `.js` post
and copies it into the project. Choosing a library post copies it into the project too.

**Configure...** opens the Post Process dialog for this setup, where you choose the post and set
its options. Option values belong to the post: choosing another post drops them.

**Update from library** appears when your post library has a newer version of a post the project
carries. A post that cannot be found or loaded is named in red.

How the post is chosen, where the copies live and how options get their values is in
[Post processors](posts/README.md#choosing-a-post).

## Folders and pattern folders

**New Folder** on a setup's right-click menu, or **Group in Folder** on selected operations,
makes a folder. A folder groups operations in the tree; they are machined in the order the tree
shows. Its page lists the **Setup** and its **Operations**, those turned off marked *(off)*. Its
right-click menu applies **Enabled**, **Regenerate Toolpaths**, **Simulate** and **Post** to all
its operations. Folders can hold folders.

### Pattern folders

On a mill, a pattern folder machines its operations at every place of a linear or circular
pattern, as a CAD pattern copies a feature: four pockets on a bolt circle, a row of six slots, a
flat every 90° round a shaft on the 4th axis. Each operation is generated once, at instance 1.
The other instances are copies of its toolpath with the same tool, speeds and feeds. The copies
are checked against the fixtures and the part, simulated and posted.

Right-click the setup and choose **New Pattern Folder**, or select operations and choose **Group
in Pattern**. Then drag more operations into the folder. **Make Pattern** on a folder's menu
turns a plain folder into one, **Make Plain Folder** back. A lathe setup does not offer these
commands.

The folder's page sets the **Pattern**. **Type** is **Linear** or **Circular**; **None (a plain
folder)** turns the pattern off.

A linear pattern has a **Direction 1**:

| Field | Default | What it does |
|---|---|---|
| **Along** | **X** | The setup's WCS **X**, **Y** or **Z**, or **Picked**: press **Pick** and click a straight edge, or a flat face for its normal. **Flip** goes the other way. |
| **Count** | 2 | Instances along this direction, the first included |
| **Spacing** | 10 mm | The distance **Spacing is** names |
| **Spacing is** | **Between neighbours** | **Between neighbours**, or **First to last** for the whole run shared out |

**Second direction (a grid)** adds a **Direction 2** with the same fields, along **Y** to start
with.

A circular pattern has an **Axis**:

| Field | Default | What it does |
|---|---|---|
| **About** | **Setup Z** | **Setup Z** through **Centre X** and **Centre Y** (in the setup's WCS), the **4th axis (A)** with each instance indexed on A, or **Picked**: a round face or a circular edge |
| **Count** | 4 | Instances round the axis, the first included |
| **Equal spacing** | On | On: the angle is the **Total angle** the instances share out (360° is all round). Off: it is the **Angle between** neighbours. |
| **Total angle** / **Angle between** | 360° | The line under it shows the resulting angle between neighbours |
| **Direction** | **Anticlockwise** | **Anticlockwise** or **Clockwise**, seen from the axis's positive end |

Both kinds end with **Instances**:

| Field | Default | What it does |
|---|---|---|
| **Skip** | none | Instance numbers not to machine, such as `3, 5`. Instance 1 is the operations as they are and is always machined. A grid numbers along direction 1 first. |
| **Order** | **By operation** | **By operation** runs each operation at every instance before the next operation, with fewer tool changes. **By instance** runs all the operations at one instance before the next. |
| **Machined** | | The pattern in a few words and how many instances are machined |

The tree shows the pattern beside the folder's name, for example *Circular 6 × 60°*. Count,
spacing, centre and angle fields take formulas.

A value that makes no pattern is refused with a message and the field goes back: a count below
1, a spacing of 0 (use **Flip** to go the other way), an angle of 0 or more than 360°, instances
that go more than once round, a skipped instance the pattern does not have, a direction or axis
set to **Picked** with nothing picked.

A pattern folder inside a pattern folder machines its operations at every combination of the
two. Patterns on the 4th axis have more notes in
[Patterns around the A axis](operations/multi-axis.md#patterns-around-the-a-axis).

## Several setups

A project holds as many setups as the part needs. They run in the order of the project tree, and
each posts as its own program.

A setup you add after the first carries on from the last one in the tree:

- the same machine;
- **Shape** **From earlier setup**, with that setup as its **Source setup**, so its stock is the
  part as the earlier setup left it, cuts and all;
- the next work offset.

The **Workholding: same as source setup** check box under the stock keeps the earlier setup's
workholding and fixtures exactly where they closed, for a second program on the same clamping: a
second work offset, another post, or the same vise moved onto the 4th axis. See
[Stock from an earlier setup](stock-and-workholding.md#stock-from-an-earlier-setup).

### Duplicating, reordering and deleting

**Duplicate** on a setup's right-click menu copies the setup with its operations, folders and
post options, and puts the copy right after it, named with *(copy)*. The copy keeps the same
machine, stock, workholding, WCS and work offset.

Drag a setup above or below another to reorder the setups. Drag operations onto another setup to
move them there: see [Dragging to reorder](main-window.md#dragging-to-reorder). A setup's stock
can only come from a setup above it, so **Source setup** lists the earlier setups only. If you
move a setup above its source, its stock can no longer be worked out: choose another **Source
setup** or **Shape**.

**Edit > Delete** (++delete++) on a selected setup deletes it with all its operations, without
asking. **Edit > Undo** brings it back. A later setup whose stock came from the deleted one needs
a new **Source setup**.

**Paste** on a setup puts copied operations at its end.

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
