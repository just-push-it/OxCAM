# The main window

The window has the **Project** tree on the left, the 3D view in the middle and the
**Properties** panel on the right. **Setup > Simulate** (++f5++) opens the **Simulation** panel
beside the properties. The toolbar runs across the top, and the status bar at the bottom shows
what the last click picked, prompts while you pick geometry, and warnings that stay until they
are dealt with.

The title bar shows the project's file name, a `*` when it has unsaved changes, and the OxCAM
version.

![The main window with a 2D pocket selected: the project tree, its toolpaths in the 3D view and its Cutting tab](images/main-window.png)

## The start hub

OxCAM opens on the start hub (**Welcome to OxCAM**), unless you open it with a file. Its buttons:

- **New project**: an empty project.
- **Import STEP model**: a new project from a STEP file.
- **Open project**: an `.ocam` file.
- **Tool libraries** and **Machine library**: the same windows as in the **Libraries** menu.

**Recent projects** lists the last 12 projects you opened or saved, with their folder and the
time they last changed. Double-click one to open it. A project whose file has gone shows
`(missing)`; right-click it and **Remove from list** to drop it.

The right-hand column shows a tip (**Next tip** for another) and **What's new** in this version.
When the update check has found a newer release, a line at the top links to it.

Untick **Show this window when OxCAM starts** to start straight in an empty project.
**File > Start Hub** (++ctrl+shift+h++) or **Help > Start Hub** opens it again.

## The project tree

The tree lists everything in the project:

- The project itself, at the top.
- **Models**: the STEP models. The **Details** column says which setups use a model as their
  stock or fixture.
- **Tools**: the project's tools, by tool number then name (`T3  10 mm 3FL`), with the diameter,
  corner radius and flute count beside them.
- **Setups**: each setup with its work offset, and its operations in program order, in their
  folders. An operation's **Details** column shows its tool number; a G-code insert shows what it
  puts into the program.
- **Sketches**: boundary sketches, once the project has one, with the operations that use them.

Click an item to show its page in the **Properties** panel. Hold the pointer over a setup, a
folder or an operation for its estimated run time; a setup's tooltip splits it into operations
and tool changes.

### Operation icons

The icon in front of an operation says where its toolpath is:

| Icon | Meaning |
| --- | --- |
| Green circle with a white tick | The toolpath is ready, and so is its in-process stock. |
| Green outlined tick | The toolpath is ready; its in-process stock is not (a turning arc while it is computed). |
| Blue turning arc | The toolpath is being generated. |
| Blue hourglass | It waits for the operations before it: it works on the stock they leave. |
| Orange triangle | The toolpath has warnings. |
| Red circle with a cross | No toolpath: it could not be generated. The operation's page says why. |
| Grey circle | No toolpath yet. |

A struck-out name is an operation that is turned off. A folder is struck out when all its
operations are.

### Selecting

Click an item to select it. ++ctrl++ and ++shift++ add operations to the selection, in one setup
or across setups; other items are selected one at a time. With several operations selected, the
right-click menu and **Delete** apply to all of them.

Double-click a setup to look at it in its isometric view (as ++alt+7++ does), and a sketch to
edit it. A double-click on a folder opens or closes it.

### Dragging to reorder

Drag operations and folders to change the program order:

- Drop between two operations or folders to put them there.
- Drop onto a folder or a setup to put them at its end. This also moves operations to another
  setup.

Drag a setup above or below another setup to reorder the setups. A folder never goes into
itself. Each move is one undo step. While the simulation is open the tree does not take drags.

### The right-click menu

Right-click an item for what applies to it:

| Item | Commands |
| --- | --- |
| Project | **Add Setup**, **New Sketch**, **Rename** |
| Model | **Add Setup for This Model**, **Rename**, **Remove** |
| Tool | **Edit Project Tools**, **Delete** |
| Setup | **Add Operation**, **New Folder**, **New Pattern Folder**, **Import Fixture**, **Simulate**, **Post Process**, **Regenerate Toolpaths**, **Machine**, **Workholding**, **Rename**, **Duplicate**, **Paste**, **Delete** |
| Operation | **Enabled**, **Regenerate Toolpath**, **Show Toolpath Data**, **Rename**, **Duplicate**, **Copy**, **Paste**, **New Folder**, **Group in Folder**, **Group in Pattern**, **Simulate**, **Post Selected**, **Delete** |
| Folder | **Enabled**, **Regenerate Toolpaths**, **New Folder**, **Make Pattern** (or **Make Plain Folder**), **Rename**, **Duplicate**, **Copy**, **Paste**, **Simulate**, **Post**, **Delete** |
| Sketch | **Edit Sketch**, **Rename**, **Delete** |

The group lines have their own: **Models** has **Import STEP** and **Import Fixture**, **Tools**
has **Project Tools** and **Tool Libraries**, **Setups** has **Add Setup**, **Sketches** has
**New Sketch**.

Pattern folders and **Group in Pattern** are for mills: a lathe setup does not offer them. See
[Pattern folders](setups.md#pattern-folders). On a setup, **Machine** and **Workholding** open
the machine library and the workholding library.

### Turning operations off

Untick **Enabled** in an operation's right-click menu to turn it off. It stays in the tree,
struck out, has no toolpath and is not posted. On a folder, **Enabled** turns all its operations
on or off. With several operations selected it applies to all of them.

### Renaming

**Edit > Rename** (++f2++) or **Rename** in the right-click menu edits the name in its line in
the tree, all of it selected. An operation's time and a setup's total are not part of it. Type
the new name and press ++enter++, or click away; ++esc++ leaves it as it was. The rename is one
undo step. The project, models, setups, operations, folders and sketches can be renamed; a
tool's name is set in **Project Tools**.

### Copy, paste and duplicate

**Edit > Copy** (++ctrl+c++) copies the operations selected in the tree, or a folder with
everything in it. **Edit > Paste** (++ctrl+v++) puts them:

- after the selected operation, in its folder;
- at the end of the selected folder;
- at the end of the selected setup.

Paste works only in the project the operations were copied from. A pasted operation keeps its
tool, parameters and the post options set for it.

**Duplicate** on an operation, folder or setup makes a copy right away, without the clipboard.

### Deleting

**Edit > Delete** (++delete++) deletes the selected operations, setup, folder, sketch, tool or
model. Deleting a folder that holds operations asks whether to **Delete Operations** or
**Keep Operations** (they move up to where the folder was). Deleting a tool that operations use
asks first; those operations are left with no tool. Removing a model asks first too: the setups
and operations that use it lose it.

Every change can be undone with **Edit > Undo** (++ctrl+z++). The menu item names the change it
undoes.

## The Properties panel

The panel shows the page of the item selected in the tree:

- **Project**: its **Name**, **Display unit** (**Millimetres** or **Inches**), **Notes** (click
  **Save notes** to keep them), the project's variables (see
  [Formulas and variables](formulas.md)) and **Check**, which says whether the project has
  problems.
- A setup: see [Setups](setups.md).
- An operation: its tabs (**Cutting**, **Geometry**, **Heights**, **Settings**, and
  **Orientation** on operations that have it). See [Operations](operations.md). When the
  toolpath has warnings or could not be generated, a box on the page says so; **No toolpath**
  heads the reason it could not be generated.
- A folder: its operations, and the pattern for a pattern folder.
- A tool: its geometry and presets. See [Tool library](tool-library.md).

With several operations selected the panel lists them. Select one to edit it.

The display unit is the unit the project's lengths show in. OxCAM keeps lengths in millimetres
either way.

## The 3D view

| Mouse | What it does |
| --- | --- |
| Left drag | Orbit about the point under the cursor |
| Middle drag | Pan |
| Wheel | Zoom, one step per notch |
| Left click | Pick the face or edge under the cursor |
| ++shift++ + left click | Add to the pick |

The orbit is a turntable by default: dragging across turns the view about its up axis, dragging
up or down tilts it, no further than straight down or straight up, so the part never rolls over.
**Edit > Preferences > General > Orbit > Free** gives a trackball instead.

The view cube in the lower left corner shows the orientation of the selected setup's work
coordinate system. Click its faces, edges and corners to look from there.

### Picking geometry

When an operation's **Geometry** tab waits for a pick, the status bar says what to pick. While
you pick a contour, hovering an edge shows the outline it belongs to. ++enter++ finishes an open contour being
picked. ++esc++, or a click outside the view and the properties panel, stops picking.

While a pick waits, the view hides the toolpaths and the stock so the part can be picked through
them. **View > Stock Outline While Picking** draws the initial stock's outline during the pick.

The status bar describes what the last click picked.

### Standard views and fit

**View > Standard Views** turns the view to **Top**, **Front**, **Right**, **Bottom**, **Back**,
**Left**, **Isometric** or **Rear isometric**, in the axes of the selected setup. The isometric
views look from the side the setup's machine says. **View > Fit All** (++f++) fits everything in
the view.

With **Edit > Preferences > General > 3D view > Orient the view to the selected toolpath** on
(the default), selecting an operation turns the view to an isometric view with the operation's
tool axis up. An operation on the side of the part on a 4th axis is then seen from the tool's
side. Turn it off and selecting never moves the view.

### Stock display

**View > Show Stock** (++ctrl+shift+k++) shows the setup's stock. Off, no stock is drawn, and
clicks reach the part inside a stock model. Hidden stock is still used to generate toolpaths and
to simulate.

**View > In-Process Stock** (++ctrl+shift+p++) shows, in place of the initial stock, the stock as
the selected operation leaves it, simulating the operations before it as needed. The project tree
shows how far each operation's in-process stock has got.

**View > Transparent Stock** makes the stock see-through, so you can watch a finishing toolpath
on the part under a roughed block.

### Toolpath display

**View > Toolpaths** chooses which toolpaths the view draws:

- **All Operations of the Setup**
- **Selected Operation Only**
- **Hidden**

The **Toolpath Display** buttons on the toolbar (**All**, **Selected**, **Hidden**) do the same.
The colours of rapids, cutting moves, plunges, ramps, leads, links and probe moves are set in
**Edit > Preferences > Colours**.

**Show Toolpath Data** in an operation's right-click menu opens its toolpath's moves in a window
of their own.

## The toolbar

The toolbar has sections, each with a caption under its buttons:

- **Toolpaths**: one menu button per kind of operation (**2D**, **Holes**, **3D**,
  **Multi-axis**, **Turning**, **Probing**, **G-code**). Each lists the operations of that kind
  to add to the current setup. The **Turning** menu also lists **Drilling**, **Tapping** and
  **Bore** for holes on the spindle axis.
- **Simulation**: **Simulate**.
- **Stock**: **Show**, **In-Process** and **Transparent**, as in the **View** menu.
- **Toolpath Display**: **All**, **Selected** and **Hidden**.
- **Pinned**: the commands you pinned, shown once you pin one.

### Pinning commands

**Edit > Preferences > Toolbar** lists every command by menu. Select one and click **Pin →**, or
double-click it, to give it a button in the **Pinned** section. **← Unpin**, or a double-click
on a pinned command, removes it. **Move Up** and **Move Down** set the order of the buttons.
Any operation type can be pinned, so the facing and 2D contour you add to every job can be one
click each.

## The menus

**File**: **New Project**, **Open Project**, **Open Recent** (with **Clear List**), **Save**,
**Save As**, **Import STEP**, **Import Fixture**, **Start Hub**, **Exit**.

**Edit**: **Undo**, **Redo**, **Copy**, **Paste**, **Delete**, **Rename**, **Preferences**.

**Setup**: **Add Setup**, **Simulate**, **Post Process**, **Post Selected**,
**Regenerate Toolpaths**, **New Sketch**, **Add Operation**. These work on the current setup: the
selected setup, the setup of the selected operation or folder, or the first setup when nothing
in one is selected. **Post Selected** posts only the operations selected in the tree, all from
one setup, as a complete program; see [Post processors](posts/README.md).

**Libraries**: see [The Libraries menu](#the-libraries-menu).

**View**: **Simulation Panel**, **Fit All**, **Standard Views**, **Show Stock**,
**In-Process Stock**, **Transparent Stock**, **Stock Outline While Picking**, **Toolpaths**.

**Help**: **Start Hub**, **Check for Updates...**, **About OxCAM**.

While the simulation is open the program is locked: the status bar says
**Simulation: the program is locked; close the simulation to edit it**, and the commands that
change the project are greyed out. Close the simulation panel to edit again.

## Keyboard shortcuts

These are the built-in keys. Every command in the menus can be given another key, or none, in
**Edit > Preferences > Keyboard Shortcuts**.

| Command | Key |
| --- | --- |
| **File > New Project** | ++ctrl+n++ |
| **File > Open Project** | ++ctrl+o++ |
| **File > Save** | ++ctrl+s++ |
| **File > Save As**, **File > Exit**, **Edit > Preferences** | The system's standard key for the command, where it has one |
| **File > Import STEP** | ++ctrl+i++ |
| **File > Start Hub** | ++ctrl+shift+h++ |
| **Edit > Undo** | ++ctrl+z++ |
| **Edit > Redo** | ++ctrl+y++ on Windows, ++ctrl+shift+z++ on Linux |
| **Edit > Copy** | ++ctrl+c++ |
| **Edit > Paste** | ++ctrl+v++ |
| **Edit > Delete** | ++delete++ |
| **Edit > Rename** | ++f2++ |
| **Setup > Simulate** | ++f5++ |
| **Setup > Post Process** | ++ctrl+p++ |
| **View > Fit All** | ++f++ or ++alt+0++ |
| **View > Standard Views > Top** | ++alt+1++ |
| **View > Standard Views > Front** | ++alt+2++ |
| **View > Standard Views > Right** | ++alt+3++ |
| **View > Standard Views > Bottom** | ++alt+4++ |
| **View > Standard Views > Back** | ++alt+5++ |
| **View > Standard Views > Left** | ++alt+6++ |
| **View > Standard Views > Isometric** | ++alt+7++ |
| **View > Standard Views > Rear isometric** | ++alt+8++ |
| **View > Show Stock** | ++ctrl+shift+k++ |
| **View > In-Process Stock** | ++ctrl+shift+p++ |

The digits of the standard views and **Fit All** work on the keypad too.

Keys that are not commands, and cannot be rebound:

| Where | Key | What it does |
| --- | --- | --- |
| 3D view | ++esc++ | Stops picking geometry |
| 3D view | ++enter++ | Finishes an open contour being picked |
| Simulation panel | ++space++ | Play or pause |
| Simulation panel | ++left++ / ++right++ | One move back or forward |
| Simulation panel | ++up++ / ++down++ | To the start of the previous or next operation |
| Sketch editor | ++s++, ++l++, ++r++, ++c++, ++a++, ++p++ | Select, Line, Rectangle, Circle, Arc, Point |
| Sketch editor | ++h++, ++v++, ++e++, ++t++, ++f++ | Horizontal, Vertical, Equal, Tangent, Fix |
| Sketch editor | ++d++ | Dimension |
| Sketch editor | ++g++ | Construction |
| Sketch editor | ++delete++ | Delete the selection |
| Sketch editor | ++esc++ | Ends the line chain being drawn, or goes back to Select |

### Changing a key

In **Edit > Preferences > Keyboard Shortcuts**, type in the search field to find a command by
name or by its key. Select the command, click the **Shortcut** field and press the key.

- **None** removes the command's key.
- **Default** puts back its built-in key.
- **Reset All** puts back every built-in key.

A key in bold differs from the built-in one. If the key you press already runs another command,
OxCAM asks whether to move it. ++esc++ cannot be bound: it stops picking.

Commands that choose one of several options can share a key, and each press moves to the next.
These are the **Toolpaths** display modes and the standard views; a shared key is marked ⟳. Give
**Toolpaths: All Operations of the Setup** and **Toolpaths: Hidden** the same key, say ++t++, and
it toggles the toolpaths on and off. Give all eight standard views one key and it steps round
the part.

The keys are saved when you click **OK**.

## Preferences

**Edit > Preferences** has five tabs. Changes apply when you click **OK**.

### General

| Preference | What it does |
| --- | --- |
| **Default units** | **Millimetres** or **Inches**: the display unit of new projects and the unit of new tools. Each project keeps its own **Display unit** on its page. |
| **Default tool library** | The library listed first when you choose an operation's tool. |
| **Language** | The language of the menus, dialogs and tooltips. **System default** follows the system. Takes effect the next time OxCAM starts. |
| **Theme** | **System (light or dark mode)**, **Light** or **Dark**: the colours of the windows. The 3D view keeps its own colours (the **Colours** tab). |
| **3D view** | **Orient the view to the selected toolpath**: see [Standard views and fit](#standard-views-and-fit). On by default. |
| **Orbit** | **Turntable** or **Free**: how a left drag turns the 3D view. |
| **Startup** | **Show the start hub when OxCAM starts**, and **Check for a newer release when OxCAM starts**. |
| **AI agents** | **Let AI agents connect to this window**. See below. |
| **Post editor** | The program that opens a post's JavaScript from **Libraries > Posts**. Empty: Notepad on Windows; on Linux, set one (for example `gedit`, or `code --wait`). |

The update check asks GitHub for the newest release's version, at most once a day. Nothing about
you or your projects is sent. When a newer one is out, the status bar and the start hub link to
it. **Help > Check for Updates...** asks at any time.

**Let AI agents connect to this window** lets an AI agent on this computer, started with
`oxcam-cli mcp --attach`, read, change and save the project open in the window. The first time
one connects after OxCAM starts, OxCAM asks you to **Allow** or **Don't Allow** it. While one is
connected the status bar says so and has a **Disconnect** button. An agent writes files in the
project's folder; anywhere else OxCAM asks you first. Only your user account can connect, and
nothing is open to the network. It is off by default.

### Keyboard Shortcuts

See [Changing a key](#changing-a-key).

### Toolbar

See [Pinning commands](#pinning-commands).

### Operation Defaults

The values new operations of each type start with. Pick the operation type on the left and set
its values. Values you changed show in bold; ↺ beside a value puts back the built-in one, or the
tool's cutting preset's for the values a preset sets (step down, step over, ramp angle).
**Restore Built-in Values** resets every value of that type. With an operation selected in the
tree, the tab opens on that operation's type.

Existing operations keep their values: the defaults apply only to operations you add from then
on.

### Colours

The colours of the 3D view: the part, the part under transparent stock, fixtures, the setup
stock, the simulated stock, each kind of toolpath move, the selection, what is under the cursor,
an operation's geometry, and the top and bottom of the background. Click a colour to change it;
↺ puts back the built-in one. **Restore Built-in Colours** resets them all.

## The Libraries menu

The libraries live on your computer, outside any project, and every project can use them. A
project keeps its own copy of what it uses, so it opens the same on another computer.

- **Tool Libraries**: your tool libraries and the project's tools in one window. See
  [Tool library](tool-library.md).
- **Machine Library**: your machines, their kinematics, travel, spindle, feeds and collision
  parts. See [Machines](machines.md).
- **Posts**: the post processors, built in, your own and the project's. Copy, rename, import,
  export and edit them, and save your defaults for their options. See
  [Post processors](posts/README.md) and [Post options](posts/README.md#post-options).
- **Workholding Library**: your vises and chucks, from STEP files. See
  [Stock and workholding](stock-and-workholding.md).
- **Turret Blocks and Tailstock Centres**: the parts a lathe's turret and tailstock use. See
  [Machines](machines.md).
- **Snippet Library**: your G-code templates for G-code inserts. See
  [G-code inserts](operations/gcode-inserts.md).

## Project files

A project is one `.ocam` file. It holds the project, its STEP models, the machine parts its
machines use, and the toolpaths last generated, so a project you open again shows its toolpaths
without generating them. **File > Save As** adds `.ocam` to the name if you leave it off.

OxCAM does not save on its own. Closing the window, opening another project or starting a new one
asks **Save changes to** the project when it has unsaved changes.

### Opening a project in two places

While a project is open, OxCAM keeps a lock file next to it: `part.ocam.lock` for `part.ocam`. It
names the program that has the project open and the computer it runs on, and goes when the
project is closed.

Open a project that another OxCAM already has open and it still opens, but the status bar says
**part.ocam is also open in another OxCAM (process 1234 on WORKSHOP-PC): saving here may
overwrite its changes.** Close it in one of them before you change it. A lock left behind by an
OxCAM that crashed on this computer is taken over without a word. A lock from another computer
counts as held, since OxCAM cannot tell whether that program still runs: if that computer
crashed with the project open, delete the `.lock` file once you are sure nothing has the project
open.

### Projects from an older version

When opening a project saved by an earlier version changes what some operations cut, OxCAM says
so once, in a **Check these operations** box that lists them. Check those toolpaths before you
post.
