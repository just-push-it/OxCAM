# Troubleshooting

Most problems show up in one of three places:

- An operation with a red cross in the project tree has no toolpath. Its page in the
  **Properties** panel shows the reason under **No toolpath**, and the tree's tooltip shows it
  too.
- A warning (an orange triangle) leaves the toolpath in place and lists what to check on the
  operation's page.
- Posting that fails shows **The program was not posted:** followed by one line per problem,
  each starting with the operation's name.

The messages below are quoted as the program writes them. Names and numbers in them (`T3`,
`'Roughing'`) are your project's.

## Why is there no toolpath?

### "choose a tool for this operation"

The operation has no tool. Pick one on its **Cutting** tab. Deleting a tool from the project
leaves the operations that used it in this state.

Some operations take only some tools: "tapping needs a tap", "tapping needs the tap's thread
pitch" (set the pitch on the tap in the tool library), and on a lathe "drilling on a lathe needs
a drill, spot drill or centre drill".

### "choose a cutting preset for T3: speeds and feeds come only from the tool's presets"

The tool has no cutting preset chosen for this operation, or none at all. OxCAM takes speeds and
feeds only from a preset. Add a preset to the tool in the [tool library](tool-library.md), then
choose it on the operation's **Cutting** tab. "the operation's cutting preset is not on tool T3;
choose one of its presets" means the preset was deleted from the tool: choose another.

### "... of the cutting preset 'Alu roughing' of T3 is 0" (a speed or feed at 0)

OxCAM never fills in a speed or a feed. A value left at 0 stops the toolpath, and the message
names the value and where to set it:

| Message | The value at 0 |
| --- | --- |
| "the toolpath cuts but the feed rate of the cutting preset 'Alu roughing' of T3 is 0: set it in the preset or in the operation's speeds and feeds" | The feed rate. |
| "the toolpath plunges but the plunge feed ... is 0" | The plunge feed. |
| "the toolpath ramps in but the ramp feed ... is 0" | The ramp feed. |
| "the toolpath leads on or off the cut but the lead feed ... is 0" | The lead feed. |
| "the toolpath links from one cut to the next at depth but the link feed ... is 0" | 3D roughing's link feed. Projects and tool libraries from before 0.5.0 have 0 there. |
| "the spindle speed of T3 is 0: set the cutting preset's cutting speed" | The spindle speed. |
| "the cutting speed of the cutting preset 'Alu roughing' of T3 is 0: set it in the preset or in the operation's speeds and feeds" | The cutting speed (the preset's or the operation's). |
| "the cutting preset 'Alu roughing' of T3 has no feed per tooth" | The preset's feed per tooth (per revolution on a turning tool). |
| "the Spindle speed is 0: set it on the operation's Cutting tab" | A lathe operation's spindle speed at constant rpm. |
| "the operation's positioning feed is 0: set it on the operation" | A probing operation's positioning feed. The measuring feed has the same message. |
| "the dwell's time is 0: set its seconds on the insert's page" | A dwell insert's time. |

Set the value in the cutting preset, so every operation with that preset gets it, or on the
operation's **Cutting** tab for this operation only. A plunge feed is its own value: OxCAM does
not use the cutting feed in its place. See [When a value is 0](tool-library.md#when-a-value-is-0).

### "select the faces or edges to machine" (no geometry)

The operation has nothing to machine. Open its **Geometry** tab and pick on the model. Other
operations say what they need in their own words:

- "No holes selected: pick hole faces in the Geometry tab" (hole operations).
- "select the edges to trace", "select the face that defines this operation (a horizontal
  face)", "select the wall faces to cut with the side of the tool".
- "a selected face no longer exists in the model; select it again" (or edge): the model was
  replaced or changed and the old pick is gone. Pick it again.
- "the operation refers to a model that is no longer in the project": the model was removed.
- "3D operations need the setup's model": the setup has no **Model**. Choose one on the setup's
  page.

### "sketch 'Boundary' has no closed profile"

A 3D operation whose machining boundary is a sketch needs closed profiles in it. Open the sketch
and close the shape, or make the stray lines construction geometry. "sketch 'Boundary' has a
profile that does not close: from X... Y... to X... Y... on the sketch" gives the two open ends.
See [The sketch editor](main-window.md#the-sketch-editor).

"choose the sketch whose closed profiles are the machining boundary" means the operation's
boundary is set to a sketch and none is chosen. "the operation's boundary sketch is no longer in
the project" means the sketch was deleted: choose another on the **Geometry** tab.

### "Avoid / trim left nothing to cut: the shank would touch the part"

With **Collisions** at **Avoid / trim**, the operation leaves out what the tool cannot reach
without its shank or holder touching the part or the workholding. Here that was everything, so
there is no toolpath. Use a tool with longer flutes or a longer stick-out, or a slimmer holder.

### "the selected floor faces away from the tool"

The pocket's floor looks away from the tool, so it would be cut from the other side, through
the part. When the operation has a **Tool orientation**, the message names the one that faces
the floor: "... at Tool orientation Tilt 0°: use Tilt 180°". Otherwise it says to machine it
from the other side, with Tool orientation Tilt 180° or another setup.

### "the bottom height is above the top height"

The operation's heights are the wrong way round. Check the **Top** and **Bottom** heights on its
**Heights** tab. "pick a face or edge for the top height" (or another height) means the height
is measured from a picked face or edge and none is picked. See
[Heights](operations.md#heights).

### "the tool does not fit in the pocket"

This is a warning. The tool is too big for the pocket, or for part of it, and the toolpath
leaves that area uncut. A 10 mm end mill does not go into an 8 mm slot. Use a smaller tool, or
add a second operation with one to clean up what the first leaves. The same goes for "the tool
does not fit along this contour" and "the tool does not fit in the area".

Hole operations skip the holes the tool does not fit and say so for each: "hole at (25.000,
40.000) is not larger than the tool; skipped", "thread mill does not fit the hole at ...;
skipped".

### "Runs into ...: not posted" (the tool hits the workholding)

The tool, its shank or its holder runs into the vise, chuck or a fixture. The operation's page
lists each place; click one to see it in the simulation. A contact is not posted. The message
ends with what to do, for example "To fix it: use a longer stick-out or a slimmer holder" or
"keep the operation's selection clear of it".

"Closer to ... than its clearance" is a warning: the tool comes within the setup's fixture
clearance but does not touch. It is posted. See [Keep-outs and collisions](keep-outs.md).

### "T3 'Drill 6.8' is not a live tool, and milling on a lathe needs one"

On a lathe, a milling or off-axis hole operation needs a live tool. Tick **Live tool** in the
tool's settings in the tool library. The machine must have live tooling too: "machine 'Lathe'
has no live tooling" means the setup's machine has none.

### "operation 'Roughing' uses coolant ..., which machine 'My VMC' does not have"

The operation's coolant is not one of the machine's. OxCAM does not swap in another one. Choose
one of the machine's coolants on the operation's **Cutting** tab or in its cutting preset, or
add the coolant to the machine in the machine library. See [Coolant](machines.md#coolant).

### "the formula of ... in operation 'Roughing' cannot be evaluated"

A field's formula has no value, for example because it uses a variable that was renamed or
deleted. The message goes on with the reason and the formula: "correct it or type a value". See
[Formulas and variables](formulas.md).

"the formula of ... in setup 'Setup 1' cannot be evaluated" is the same for a setup's field. It
stops every operation of that setup, and of the setups whose stock comes from it.

"the formula of ... of model 'bracket' cannot be evaluated" means a formula in the model's
position or rotation, on its page, has no value. The setups that hold the model as their part,
stock or fixture do not generate until it is fixed.

### The operation is struck out

It is turned off: no toolpath, not posted. Tick **Enabled** in its right-click menu.

### The hourglass does not go away

An hourglass means the operation waits for the in-process stock the operations before it leave.
It is generated once they are. If one of those has no toolpath, fix that one first. The
operation's tooltip names the operations it waits for.

## Why is my toolpath not what I changed?

OxCAM generates a toolpath again whenever the operation or anything it depends on changes, and
keeps generated toolpaths in the project file. If a toolpath looks stale, **Setup > Regenerate
Toolpaths** throws away the setup's toolpaths and simulations and generates them all again.
**Regenerate Toolpath** in an operation's right-click menu does it for one operation.

After opening a project saved by an earlier version, OxCAM may show **Check these operations**:
the new version cuts those operations differently. Look at their toolpaths before you post.

## Why does posting fail?

[When posting is refused](posting.md#when-posting-is-refused) lists what OxCAM checks before it
writes a program. The messages:

### "setup 'Setup 1': machine '...' is neither a built-in machine (in ...) nor in the project"

The setup's machine is missing: the page shows **Not found:** in its place. Choose one under
**Machine** on the setup's page. If it is one of OxCAM's own machines, its file is missing from
the folder the message names: install OxCAM again.

### "motion in X spans 812.000 mm but the axis travel is 762.000 mm"

The setup's toolpaths move further along that axis than the machine's travel. OxCAM compares the
span of the moves (from the lowest to the highest position) with the travel set in the machine
library, since it does not know where you will set the work offset. Check the clearance and
retract heights, the leads and the stock size; a long part may need two setups. If the machine's
travel is wrong, fix it in **Libraries > Machine Library**. See [Machines](machines.md).

### "spindle speed 12000 rpm is above the machine's spindle max 8000 rpm"

The preset's speed is more than the machine runs. OxCAM does not lower it for you. The message
says where to change it: "lower it in the cutting preset or the operation's speeds and feeds, or
raise the spindle max in the machine library". The same goes for "spindle speed ... is below the
machine's spindle min", "... feed ... mm/min is above the machine's max feed" and "live tool
speed ... is above the machine's live tool max".

A turning operation's **Spindle speed** or **Spindle limit** above the machine's **Spindle max**
is refused earlier, when the toolpath is generated: "operation 'Rough turn' has a Spindle limit
of 4000 rpm, but the spindle of machine 'Lathe' turns at most 3000 rpm".

### "the post 'My VMC' is not for mill4_a machines"

The post writes for other machines than the setup's. Choose a post that lists the machine's
kinematics; see [Choosing a post](posts/README.md#choosing-a-post).

### "this post takes no tap cycle, and plain moves cannot reverse the spindle ..."

The message ends "... at the bottom of the hole". The post does not take the tapping cycle the
operation uses. Drilling and boring cycles a post does not take become plain moves, but a tap
cannot. Choose a post that takes the cycle, or add it to the post's manifest (see
[Writing a post](posts/writing-posts.md)). For peck tapping the operation says it straight away:
"the post 'My VMC' takes no peck tapping cycle".

### "the post has no handler '...' for the optional stop of the G-code insert 'Check jaws'"

The post has no way to write that G-code insert. OxCAM never drops an insert. Add the method the
message names to the post, or turn the insert off.

### "work offset 7: My VMC has ..." or "work offset 7: the machine has 6"

The setup's work offset is beyond what the post or the machine has. Choose another on the setup's
page, or raise **Work offsets** in the machine library.

### "the setup has no enabled operations with toolpaths"

Every operation of the setup is turned off or has no toolpath. **Setup > Post Process** with no
setup at all says **Add a setup with operations first.**

### "The selected toolpaths are turned off"

**Post Selected** posts only operations that are turned on. Tick **Enabled** on the ones to post.
Selected operations from two setups are refused too ("The selected toolpaths are in 2 setups"):
a program is one setup's. With nothing selected it says **Select the toolpaths to post in the
project tree first.**

### "setup 'Sub' takes its part by a transfer from setup 'Main'"

On a lathe with a sub-spindle, the setup on the sub-spindle gets its part from a
**Sub-spindle transfer** in the main spindle's setup, and one program runs both. Post the setup
the message names ("post setup 'Main', whose program runs both").

**Post Selected** has the matching refusal: "operations of the sub-spindle's setup are posted
with the transfer that hands it the part: select the transfer too". Add the transfer operation
to the selection.

"the post '...' does not write a sub-spindle's work or the transfer to it" means the post cannot
write such a program: choose one that does.

## What does a collision in the simulation mean?

The **Collisions** list of the simulation panel names the operation, what collided and the
moves, for example "Roughing: holder collision, moves 412–418". Double-click a line to go there.

| Kind | What happened |
| --- | --- |
| **holder** | The tool holder touched material. |
| **shank** | The part of the tool that does not cut touched material: the flutes are too short for that depth. |
| **rapid** | A rapid move cut material. |
| **no hole** | A tap went into solid material, with no hole to run in. |
| **probe** | A probe's stylus met material where its move expects no touch. |

"Roughing: machine Spindle / Table, moves ..." is two parts of the machine model hitting each
other. "Roughing: tool holder hits Vise ..." is the tool hitting the workholding.

A holder collision on a 3D roughing pass in a deep pocket usually wants a longer stick-out; a
rapid collision usually wants a higher retract height or clearance. Tick
**Stop on collision** to pause the playback at each one. See [Simulation](simulation.md).

## Another OxCAM has my project open

The status bar says "part.ocam is also open in another OxCAM (process 1234 on WORKSHOP-PC):
saving here may overwrite its changes." The project opened, but another OxCAM has it open too.
Close it in one of them. When the other one is on a computer that crashed, delete
`part.ocam.lock` next to the project once you are sure nothing has it open. See
[Opening a project in two places](main-window.md#opening-a-project-in-two-places).

Command-line edits (`oxcam-cli edit`) of a project open in the window are refused with "part.ocam
is open in OxCAM. Edit it there with `oxcam-cli mcp --attach`, or close it first." See
[The command line](cli.md) and [AI agents](ai-agents.md).

## A STEP file does not import

**Import failed** shows "Could not import" with the file's name and the reason:

- "not readable STEP data: part.step": the file is not a STEP file OxCAM can read, or it is
  damaged. Export it again from the CAD program, as AP203, AP214 or AP242.
- "damaged STEP data in part.step: #120: ...": the entry with that number, part of the geometry or
  of how the assembly is put together, could not be read. Export the file again. A colour, layer or
  other display entry that can't be read doesn't stop the import: the part only loses that colour.
- "STEP data contains no transferable shape: part.step": the file has no solid or surface in
  it, for example only a drawing or an empty assembly. Export the body itself.

## A project does not open

**Open failed** shows "Could not open" with the file's name and the reason. See
[When a project does not open](project-files.md#when-a-project-does-not-open).

## I cannot change anything

The simulation is open. The status bar says **Simulation: the program is locked; close the
simulation to edit it**. Close the simulation panel.

## OxCAM does not start on Linux

The system says something like "error while loading shared libraries: libOpenGL.so.0: cannot
open shared object file". OxCAM brings the X11 libraries a system may lack in its `lib/` folder,
but takes fonts, OpenGL and X11 itself from the system. On Debian and Ubuntu install them with:

```bash
sudo apt install libgl1 libopengl0 libx11-xcb1 fontconfig
```

`oxcam-cli` needs `libgl1` as well. On a server with no display, run `oxcam-cli render` under
`xvfb-run`.

The AppImage says "No suitable fusermount binary found": install the `fuse3` package.

"version `GLIBC_2.35' not found" (or a higher number) means the system is older than the build:
OxCAM's Linux download needs glibc 2.35 or newer (Debian 12, Ubuntu 22.04 or newer).
