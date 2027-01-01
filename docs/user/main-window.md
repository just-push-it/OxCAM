# The main window

The window has the **Project** tree on the left, the 3D view in the middle and the
**Properties** panel on the right. **Setup > Simulate** (++f5++) opens the **Simulation** panel
beside the properties. The toolbar runs across the top and the [status bar](#the-status-bar)
along the bottom.

The title bar shows the project's file name, a `*` when it has unsaved changes, and the OxCAM
version.

![The main window with a 2D pocket selected: the project tree, its toolpaths in the 3D view and its Cutting tab](images/main-window.png)

## The start hub

OxCAM opens on the start hub (**Welcome to OxCAM**), unless you start it with a file. Its
**Start** buttons:

| Button | What it does |
| --- | --- |
| **New project** | Starts an empty project. |
| **Import STEP model** | Starts a new project from a STEP file. |
| **Open project** | Opens an `.ocam` file. |
| **Tool libraries** | Opens the same window as **Libraries > Tool Libraries**. |
| **Machine library** | Opens the same window as **Libraries > Machine Library**. |

**Recent projects** lists the last 12 projects you opened or saved, with their folder and the
time they last changed. Double-click one to open it, or right-click it and choose **Open**. A
project whose file has gone shows `(missing)`; right-click it and choose **Remove from list** to
drop it.

The right-hand column shows a **Tip** (**Next tip** for another) and **What's new** in this
version. When the update check has found a newer release, a line at the top links to it.

Untick **Show this window when OxCAM starts** to start straight in an empty project.
**File > Start Hub** (++ctrl+shift+h++) or **Help > Start Hub** opens it again.

## The project tree

The tree has two columns, **Item** and **Details**. It lists everything in the project:

| Line | What it shows |
| --- | --- |
| The project | Its name, at the top. |
| **Models** | The STEP models. The eye in front of a name [hides the model](#hiding-a-model) in the 3D view. The **Details** column says which setups use a model as their stock or fixture. |
| **Tools** | The project's tools, by tool number then name (`T3  10 mm 3FL`), with the diameter, corner radius and flute count beside them. |
| **Setups** | Each setup with its work offset, and its operations in program order, in their folders. An operation's **Details** column shows its tool number; a G-code insert shows what it puts into the program. |
| **Inspection** | The part's inspection plan and the parts recorded against it. See [Inspections](inspections.md). |
| **Sketches** | Boundary sketches, once the project has one, with the operations that use them. |

Click an item to show its page in the **Properties** panel.

Hold the pointer over an operation for a summary: its type, tool and cutting preset, where its
toolpath is, the estimated time, the number of moves, the feed and rapid lengths, its warnings
and the state of its in-process stock. A folder's tooltip gives the number of operations, how
many are turned off and their estimated run time. A setup's tooltip splits its run time into
operations and tool changes.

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

A G-code insert shows its own icon, a page with lines, unless it has warnings or an error.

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

With several operations selected, the menu leaves out **Rename** and **Show Toolpath Data**, and
**Regenerate Toolpath** reads **Regenerate Toolpaths**.

On an operation, **New Folder** adds an empty folder after it, and **Group in Folder** puts the
selected operations into a new one. A folder's **Post** posts the folder's operations as
**Post Selected** does; see
[Posting some of the operations](posting.md#posting-some-of-the-operations).

Pattern folders and **Group in Pattern** are for mills: a lathe setup does not offer them. See
[Pattern folders](setups.md#pattern-folders). On a setup, **Machine** and **Workholding** open
the machine library and the workholding library.

While the simulation is open the tree has no right-click menu, and the status bar says
**Close the simulation to edit the program.**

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

### Undo and redo

Every change to the project can be undone with **Edit > Undo** (++ctrl+z++) and done again with
**Edit > Redo**. The menu items name the change, for example **Undo Add Pocket**.

## The Properties panel

The panel shows the page of the item selected in the tree:

| Selected | The page |
| --- | --- |
| The project | Its **Name**, the **Part**, **Material** and **Programmer** for the [setup sheet](setup-sheets/README.md), the **Display unit** (**Millimetres** or **Inches**), **Notes** (click **Save notes** to keep them), the **Variables** table (see [Formulas and variables](formulas.md)) and **Check**, which says **No problems found.** or names the first problem. |
| A model | Its **Name**, the file it was **Imported from**, and its **Geometry**: size, volume, number of faces, the holes along Z, and the setups it is the stock or a fixture of. The **Position** and **Turn and align** sections move it in the project; see [The model's page](project-files.md#the-models-page). |
| A tool | Read-only: its name, type, diameter, flute length, flutes and number of presets. **Edit project tools…** opens the [tool library](tool-library.md). |
| A setup | See [Setups](setups.md). |
| An operation | Its tabs (**Cutting**, **Geometry**, **Heights**, **Settings**, and **Orientation** on operations that have it). See [Operations](operations.md). When the toolpath has warnings or could not be generated, a box on the page says so; **No toolpath** heads the reason it could not be generated. |
| A folder | Its setup and operations, and the **Pattern** for a pattern folder. See [Pattern folders](setups.md#pattern-folders). |
| A sketch | Its **Name**, **Plane**, **Constraints** and **Profiles**, and **Edit Sketch**. See [The sketch editor](#the-sketch-editor). |
| The **Inspection** item | The **Plan** and **Parts** tabs. See [Inspections](inspections.md). |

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
you pick a contour, hovering an edge shows the outline it belongs to. ++enter++ finishes an open
contour being picked. ++esc++, or a click outside the view and the properties panel, stops
picking. A **Pick** or **Select** button always waits for your next click in the view: it does not take
what is already selected there.

While a pick waits, the view hides the toolpaths and the stock so the part can be picked through
them. **View > Stock Outline While Picking** draws the initial stock's outline during the pick.

The status bar describes what the last click picked. A face shows its kind of surface and its
area, with the diameter for a cylinder. An edge shows its length; a circle or an arc shows its
diameter.

### Standard views and fit

**View > Standard Views** turns the view to **Top**, **Front**, **Right**, **Bottom**, **Back**,
**Left**, **Isometric** or **Rear isometric**, in the axes of the selected setup. The isometric
views look from the side the setup's machine says. **View > Fit All** (++f++) fits everything in
the view.

Selecting an operation leaves the view where it is. **Double-click** an operation in the project
tree to turn the view to an isometric view with the operation's tool axis up. An operation on the
side of the part on a 4th axis is then seen from the tool's side. Changing the selected
operation's orientation turns the view to its new tool axis. Selecting an operation in a setup
on a machine with a different orientation from the last one also turns the view to it. While a
simulation is open, selecting or double-clicking an operation leaves the view where it is.

### Hiding a model

Click the eye in front of a model in the project tree to hide it in the 3D view. Click it again to
show it. A hidden model is not drawn and cannot be picked in the view, but you can still select it in
the tree. Toolpaths, simulation and collision checks still use it. All models show again when you
reopen the project.

The setup's stock model stays drawn when you click its eye, and clicks reach the part inside it.
**View > Show Stock** hides the stock.

To hide and show the selected model with a key, give **Show or Hide Model** one in
**Edit > Preferences > Keyboard Shortcuts**.

### Stock display

**View > Show Stock** (++ctrl+shift+k++) shows the setup's stock. Off, no stock is drawn, and
clicks reach the part inside a stock model. Hidden stock is still used to generate toolpaths and
to simulate. In a mill setup whose vise holds stock **From earlier setup**, the stock shows as the
earlier setups left it.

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

### Toolpath data

**Show Toolpath Data** in an operation's right-click menu opens the **Toolpath data** window for
that operation. Each operation has its own window, and it follows the toolpath as it is
generated again.

The line at the top gives the number of moves, the tool number and diameter, the spindle speed
(or, at constant surface speed, the surface speed and the highest rpm) and where the toolpath
starts. The table under it has one row per move, in program order:

| Column | What it holds |
| --- | --- |
| **#** | The move's number. |
| **Type** | **Rapid**, **Linear**, **Arc CW**, **Arc CCW**, **Dwell**, a probe move, or the kind of canned cycle. |
| **Purpose** | **Rapid**, **Cut**, **Plunge**, **Ramp**, **Lead-in**, **Lead-out**, **Link** or **Probe**: which of the operation's feeds the move runs at. |
| **X**, **Y**, **Z** | Where the tool tip ends the move, in the setup's work coordinates, before the post processor. On a turning toolpath X is a radius. |
| **Feed** | The move's feed per minute, as the toolpath holds it. |
| **Arc plane**, **Centre X**, **Centre Y**, **Centre Z**, **Radius** | The arc's plane, centre and radius. Shown when the toolpath has arcs. |
| **Axis I**, **Axis J**, **Axis K** | The tool axis. Shown for a multi-axis toolpath. |
| **Details** | A dwell's time, a thread's pitch, and a canned cycle's top, bottom, retract, peck and dwell. |

When the operation has no toolpath, the window says why in place of the table.

## The sketch editor

A sketch is a drawing on a plane whose closed profiles are the machining boundary of a 3D
operation (see [3D milling](operations/milling-3d.md)).

**Setup > New Sketch** adds a sketch and opens it. Select a flat face in the 3D view first to
draw on that face; the sketch then follows the face. With no flat face selected, the sketch is
on the XY plane of the current setup's WCS. To open an existing sketch, double-click it in the
tree, or use **Edit Sketch** on its page or in its right-click menu.

The editor takes the place of the 3D view. It shows a grid, the plane's axes and the outlines of
the models' flat faces that are parallel to the plane. While it is open the project tree and
the commands that change the project are greyed out, and **Edit > Undo** and **Edit > Redo**
step through the changes to the sketch.

Middle drag pans, and so does a right drag while **Select** is the tool. The wheel zooms. A
click snaps to a point of the sketch, to a corner of the models' outlines and to the plane's
origin.

### Drawing

| Tool | Key | What it draws |
| --- | --- | --- |
| **Select** | ++s++ | Selects shapes and constraints (++shift++ adds to the selection) and drags points. |
| **Line** | ++l++ | Lines from click to click. ++esc++ or a right click ends the chain. A line drawn within 2° of level or upright is made horizontal or vertical. |
| **Rectangle** | ++r++ | A rectangle from two corners. |
| **Circle** | ++c++ | A circle from its centre and a point on it. |
| **Arc** | ++a++ | An arc from its centre, start and end, counter-clockwise. |
| **Point** | ++p++ | A point. |

**Construction** (++g++) makes the selected lines, circles or arcs construction geometry, or
turns them back. Construction geometry helps constrain the sketch and is not part of the
boundary. **Delete** (++delete++) deletes the selection, and **Fit** shows the whole sketch.

### Constraints and dimensions

Select the shapes, then click the constraint. When the selection does not suit it, the line
under the drawing says what to select.

| Constraint | Key | Select |
| --- | --- | --- |
| **Coincident** | | Two points, to put them at one place. |
| **Horizontal** | ++h++ | A line, or two points, to make them level. |
| **Vertical** | ++v++ | A line, or two points, to make them upright. |
| **Parallel** | | Two lines. |
| **Perpendicular** | | Two lines. |
| **Equal** | ++e++ | Two lines, for one length, or two circles or arcs, for one radius. |
| **Tangent** | ++t++ | A line and a circle or arc, or two circles or arcs. |
| **Concentric** | | Two circles or arcs. |
| **Midpoint** | | A point and a line, to put the point at the line's middle. |
| **On** | | A point and a line, circle or arc. |
| **Symmetric** | | Two points and a line. |
| **Fix** | ++f++ | A point, to hold it where it is. |

**Dimension** (++d++) dimensions the selection and asks for the value:

| Selection | Dimension |
| --- | --- |
| A line | Its length |
| A circle | Its diameter |
| An arc | Its radius |
| Two points, or a point and a line | The distance between them |
| Two lines | The angle between them, or the distance when they are parallel |

The arrow on the **Dimension** button has **Horizontal distance** and **Vertical distance** for
two points, and **Radius** and **Diameter** for a circle or an arc. Double-click a dimension to
change its value.

### The status line and finishing

The line under the drawing says how far the sketch is constrained: **Fully constrained**, the
number of degrees of freedom left (what can still move is drawn blue), or **Over-constrained**
when constraints conflict (drawn red) or add nothing. It also counts the closed profiles and the
open chains. Only closed profiles make a boundary.

**Finish Sketch** keeps the changes as one undo step. **Cancel** drops them.

## The toolbar

The toolbar has sections, each with a caption under its buttons:

| Section | Buttons |
| --- | --- |
| **Toolpaths** | One menu button per kind of operation (**2D**, **Holes**, **3D**, **Multi-axis**, **Turning**, **Probing**, **G-code**). Each lists the operations of that kind to add to the current setup. The **Turning** menu also lists **Drilling**, **Tapping** and **Bore** for holes on the spindle axis. |
| **Simulation** | **Simulate**. |
| **Stock** | **Show**, **In-Process** and **Transparent**, as in the **View** menu. |
| **Toolpath Display** | **All**, **Selected** and **Hidden**. |
| **Pinned** | The commands you pinned, shown once you pin one. |

Hold the pointer over a button, or over an operation in a **Toolpaths** menu, to see what it is
for.

### Pinning commands

**Edit > Preferences > Toolbar** lists every command by menu. Select one and click **Pin →** to
give it a button in the **Pinned** section. Any operation type can be pinned, so the facing and
2D contour you add to every job can be one click each. See
[Toolbar](preferences.md#toolbar) in the preferences.

## The menus

The **Setup** menu and the toolbar work on the current setup: the selected setup, the setup of
the selected operation or folder, or the first setup when nothing in one is selected.

### File

| Entry | What it does |
| --- | --- |
| **New Project** | Starts a new, empty project. |
| **Open Project** | Opens a saved project (`.ocam`). |
| **Open Recent** | Lists the projects you opened or saved last. **Clear List** empties it. |
| **Save** | Saves the project. A project that has no file yet asks for one, as **Save As** does. |
| **Save As** | Saves the project under a new name. |
| **Import STEP** | Imports a STEP model into the project. When the project has no setup yet, OxCAM adds one for the model. |
| **Import Fixture** | Imports a STEP model as a fixture of the current setup. See [Fixtures](stock-and-workholding.md#fixtures). |
| **Export Setup Sheet** | Writes a PDF or HTML setup sheet of the project. See [Setup sheets](setup-sheets/README.md). |
| **Start Hub** | Opens [the start hub](#the-start-hub). |
| **Exit** | Closes OxCAM. |

[Project files and saving](project-files.md) covers these in depth.

### Edit

| Entry | What it does |
| --- | --- |
| **Undo**, **Redo** | Undo the last change, or redo the change undone last. See [Undo and redo](#undo-and-redo). |
| **Copy**, **Paste** | Copy the operations selected in the tree and paste them. See [Copy, paste and duplicate](#copy-paste-and-duplicate). |
| **Delete** | Deletes the items selected in the tree. See [Deleting](#deleting). |
| **Rename** | Renames the item selected in the tree. See [Renaming](#renaming). |
| **Preferences** | Opens the [preferences](preferences.md). |

### Setup

| Entry | What it does |
| --- | --- |
| **Add Setup** | Adds a setup for the model selected in the tree, or for the project's first model. See [Setups](setups.md). |
| **Simulate** | Simulates the current setup on its stock. See [Simulation](simulation.md). |
| **Post Process** | Shows the post and its options, then posts the current setup as a program. See [Posting a program](posting.md). |
| **Post Selected** | Posts only the operations selected in the tree, all from one setup, as a complete program. Operations turned off are not posted. See [Posting some of the operations](posting.md#posting-some-of-the-operations). |
| **Regenerate Toolpaths** | Generates the toolpaths of the current setup again. See [Generating the toolpaths](operations.md#generating-the-toolpaths). |
| **New Sketch** | Draws a boundary sketch. See [The sketch editor](#the-sketch-editor). |
| **Add Operation** | A submenu for each group of operations (**2D**, **Holes**, **3D**, **Multi-axis**, **Turning**, **Probing**, **G-code**). See [Adding an operation](operations.md#adding-an-operation). |

### Libraries

| Entry | What it opens |
| --- | --- |
| **Tool Libraries** | Your tool libraries and the project's tools in one window. See [Tool library](tool-library.md). |
| **Machine Library** | Your machines: kinematics, travel, spindle, feeds and collision parts. See [Machines](machines.md). |
| **Posts** | The post processors, built in, your own and the project's, and your defaults for their options. See [Managing posts](posts/README.md#managing-posts) and [Post options](posts/README.md#post-options). |
| **Setup Sheets** | The setup sheet generators, built in and your own. See [Managing generators](setup-sheets/README.md#managing-generators). |
| **Workholding Library** | Your vises and chucks, from STEP files. See [The workholding library](stock-and-workholding.md#the-workholding-library). |
| **Turret Blocks and Tailstock Centres** | The parts a lathe's turret and tailstock use. See [Machines](machines.md). |
| **Snippet Library** | Your G-code templates for G-code inserts. See [G-code inserts](operations/gcode-inserts.md). |

See also [The Libraries menu](#the-libraries-menu).

### View

| Entry | What it does |
| --- | --- |
| **Simulation Panel** | Shows or hides the simulation panel. |
| **Fit All** | Fits everything in the view. |
| **Standard Views** | **Top**, **Front**, **Right**, **Bottom**, **Back**, **Left**, **Isometric** and **Rear isometric**. See [Standard views and fit](#standard-views-and-fit). |
| **Show Stock**, **In-Process Stock**, **Transparent Stock** | See [Stock display](#stock-display). |
| **Stock Outline While Picking** | Draws the initial stock's outline while a pick waits. See [Picking geometry](#picking-geometry). |
| **Toolpaths** | **All Operations of the Setup**, **Selected Operation Only** or **Hidden**. See [Toolpath display](#toolpath-display). |

### Help

| Entry | What it does |
| --- | --- |
| **Start Hub** | Opens [the start hub](#the-start-hub). |
| **Documentation** | Opens this documentation in the browser, for the version you have. |
| **Report a Bug...** | See [Reporting a bug](#reporting-a-bug). |
| **Check for Updates...** | Asks GitHub whether a newer release of OxCAM is out. In the OxCAM from the Microsoft Store it opens OxCAM's page there. See [The update check](preferences.md#the-update-check). |
| **About OxCAM** | Shows the version and the licence. |

#### Reporting a bug

**Help > Report a Bug...** lists what a report would say about your OxCAM: its version and build,
your operating system, and the machine and post of the current setup. Untick what you want to
leave out. Your project, its files and their names are never part of it.

**Open GitHub Issue** opens GitHub's bug form in your browser with the ticked lines filled in. Say
there what happened, attach files if you want to, and submit it. Nothing is posted until you do.
This needs a GitHub account.

Without a GitHub account, **Copy Report** copies the ticked lines, to paste into an email or a
message on the [OxCAM Discord server](https://discord.gg/kUUKaJesYF).

### While the simulation is open

While the simulation is open the program is locked: the status bar says
**Simulation: the program is locked; close the simulation to edit it**, and the commands that
change the project are greyed out. Close the simulation panel to edit again.

## The status bar

The left of the status bar shows what the last click picked, the prompt while you pick geometry,
and short messages such as **Saved** or **Imported part.step**. On the right it shows, when they
apply:

- the simulation's lock, **Simulation: the program is locked; close the simulation to edit it**;
- a link to a newer release, **OxCAM 0.6.0 is available**;
- the warning that [another OxCAM has the project open](#opening-a-project-in-two-places);
- whether [AI agents](ai-agents.md) are allowed or connected, with a **Disconnect** button.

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

In **Edit > Preferences > Keyboard Shortcuts**, select the command, click the **Shortcut** field
and press the key. **None** removes the command's key and **Default** puts back the built-in
one. ++esc++ cannot be bound: it stops picking.

The **Toolpaths** display modes and the standard views can share a key, and each press then
moves to the next. Give **Toolpaths: All Operations of the Setup** and **Toolpaths: Hidden** the
same key, say ++t++, and it toggles the toolpaths on and off.
[Keyboard Shortcuts](preferences.md#keyboard-shortcuts) in the preferences has the rest.

## Preferences

**Edit > Preferences** has six tabs. Changes apply when you click **OK**.

| Tab | What it sets |
| --- | --- |
| **General** | The default units and tool library, the language, the theme, how the 3D view orbits, the start hub and update check at startup, AI agents, and the post editor. |
| **Keyboard Shortcuts** | The key of every command. |
| **Toolbar** | The commands in the toolbar's **Pinned** section. |
| **Operation Defaults** | The values new operations of each type start with. |
| **Colours** | The colours of the 3D view. |
| **Inspection Tolerances** | The tolerances new inspection measurements start with. |

[Preferences](preferences.md) describes each of them.

## The Libraries menu

The libraries live on your computer, outside any project, and every project can use them. A
project keeps its own copy of what it uses, so it opens the same on another computer.
[Libraries](libraries.md) says what each library holds, where it is kept and what a project
copies; the [Libraries menu table](#libraries) above links to the page for each one.

## Project files

A project is one `.ocam` file. It holds the project, its STEP models, the machine parts its
machines use, and the toolpaths last generated. OxCAM does not save on its own: closing the
window, opening another project or starting a new one asks **Save changes to** the project when
it has unsaved changes. [Project files and saving](project-files.md) covers what the file holds,
opening and saving, importing models and
[projects from other versions](project-files.md#projects-from-other-versions).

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
