# Project files and saving

A project is one `.ocam` file. It carries everything the job needs, so you can copy it to
another computer and open it there without your libraries.

## What a project file holds

An `.ocam` file is a zip archive with these entries:

| Entry | What it is |
| --- | --- |
| `project.json` | The project: its name, part, material, programmer, display unit, notes and variables, the models' names and placements, the tools with their holders and cutting presets, the machines, the workholding, the setups and their operations, the sketches, the inspection plan and the recorded parts. |
| `models/<hash>.step` | The STEP file of each model, fixture, workholding part and lathe fitting, as you imported it. |
| `machines/<hash>.step`, `machines/<hash>.stl` | The CAD of the machines the setups use. |
| `cache/toolpaths.json` | The toolpaths last generated. See [Saved toolpaths](#saved-toolpaths). |

Each embedded file is named by the SHA-256 hash of its content. OxCAM checks the hashes when it
opens the project, and refuses a file whose content does not match.

A project keeps its own copy of what it takes from your libraries: the tools an operation uses
(see [Tool library](tool-library.md)), the machine of each setup (see [Machines](machines.md)),
the workholding and lathe fittings (see [Stock and workholding](stock-and-workholding.md)), the
snippets of its G-code inserts (see [G-code inserts](operations/gcode-inserts.md)) and a post
chosen from your library or from a file (see [Posting a program](posting.md)). Changing a
library later does not change the project.

## New, open and save

| Command | Key | What it does |
| --- | --- | --- |
| **File > New Project** | The system's key for New | Starts an empty project. Its display unit is the **Default units** preference. |
| **File > Open Project** | The system's key for Open | Opens an `.ocam` file. |
| **File > Open Recent** | | The last 12 projects you opened or saved. One whose file has gone is greyed out. **Clear List** empties the list. |
| **File > Save** | The system's key for Save (++ctrl+s++) | Saves the project to its file. A project with no file yet asks for one, as **Save As** does. |
| **File > Save As** | The system's key for Save As | Saves the project to another file, which becomes the project's file. The name offered is the project's name. OxCAM adds `.ocam` if you leave it off. |
| **File > Start Hub** | ++ctrl+shift+h++ | Opens the start hub. See [The start hub](main-window.md#the-start-hub). |
| **File > Exit** | The system's key for Quit | Closes OxCAM. |

A value you are still typing in the **Properties** panel is taken before the project is saved.

You can also start OxCAM with a file: `oxcam-gui part.ocam` opens that project, and
`oxcam-gui part.step` starts a new project from that STEP file. The start hub does not show
then.

The title bar shows the project's file name, or the project's name while it has no file, and a
`*` when there are unsaved changes.

### Unsaved changes

OxCAM does not save on its own, and keeps no backup copies. When the project has unsaved
changes, **New Project**, **Open Project**, **Open Recent**, the start hub's buttons and closing
the window ask **Save changes to** the project, with **Save**, **Discard** and **Cancel**.
**Cancel** goes back to the project. If the save fails, the project stays open.

Changes to a sketch or a
[placement on the machine](setups.md#placing-the-work-on-the-machine) you have not finished count
too: **Save** finishes it and saves it with the project, **Discard** drops them, and **Cancel**
leaves it open as it was.

### When a project does not open

**Open failed** shows "Could not open" with the file's name and the reason. The file is not an
OxCAM project, it is damaged (an embedded file is missing or does not match its hash), or a
newer version of OxCAM saved it.

## Projects from other versions

`project.json` carries a format version. This version of OxCAM writes format version 15.

An older project (format version 1 to 14) is brought up to date as it is opened. The file on
disk changes only when you save. Once saved, the project is in the current format, and an older
OxCAM that does not know that format refuses it.

A project in a newer format than this OxCAM knows does not open: the message says its version
"is newer than this build supports".

When bringing an older project up to date changes what some operations cut, OxCAM says so once
after it opens, in a **Check these operations** box that lists them. Check those toolpaths
before you post.

## Saved toolpaths

Saving a project stores the toolpath of every enabled operation that has one, in
`cache/toolpaths.json`. When you open the project again, those toolpaths show at once and are
not generated again.

Each toolpath is stored with a key made from everything it depends on: the operation, its
setup, its tool, the models, the OxCAM version and the revision of the toolpath generators. A
saved toolpath is used only while its key still matches. OxCAM generates the toolpath again when:

- you change the operation, or anything it depends on;
- you open the project in another version of OxCAM, or one whose generators cut differently.

The saved toolpaths are optional. A project without them, or with ones that cannot be read,
opens normally and generates its toolpaths.

**Setup > Regenerate Toolpaths** drops the stored toolpaths of the current setup and generates
them again from the same inputs.

Simulations are not part of the project. OxCAM keeps them in a cache folder on your computer
(see [Where OxCAM keeps its files](#where-oxcam-keeps-its-files)), so a project you open again
shows its in-process stock without simulating again. See [Simulation](simulation.md).

## Importing models

**File > Import STEP** (++ctrl+i++) adds a STEP file (`.step` or `.stp`) to the project as a
model. If the project has no setup yet, OxCAM adds one for the model. **Import STEP model** on
the start hub does the same in a new project.

**File > Import Fixture** adds a STEP file as a fixture of the current setup. It is also in a
setup's right-click menu. See [Stock and workholding](stock-and-workholding.md).

The file is read in the background, and the status bar says **Importing** with its name until
it is done. The STEP file is copied into the project, so the project does not need the original
afterwards. A STEP file's own length unit is read, and the model comes in at its real size
whatever the project's display unit.

When a file cannot be read, **Import failed** gives the reason. See
[A STEP file does not import](troubleshooting.md#a-step-file-does-not-import).

Right-click a model in the project tree for **Add Setup for This Model**, **Rename** and
**Remove**. **Remove** asks first: setups and operations that use the model lose it too. OxCAM refuses
to remove a model while the stock of a setup is sized from it or is that model. Change the setup's
stock, or delete the setup, and then remove the model.

### The model's page

Select a model in the project tree to show its page in the **Properties** panel. It has the
model's **Name** and the file it was **Imported from**. The **Geometry** box shows its **Size**,
**Volume**, number of **Faces** and the holes along Z, and which setups use it as a fixture or
as stock.

**Position** places the model in the project: **Origin** X, Y and Z, and **Rotation** about X,
Y and Z. The turns apply about X, then Y, then Z, about the model's origin. Move a fixture or a
stock model here to put it where it sits against the part.

**Turn and align** moves the model without typing coordinates:

| Heading | What it does |
| --- | --- |
| **Turn about its centre** | The **Turn about** buttons turn the model by **Angle** about the project's X, Y or Z axis, around the model's centre. |
| **Align with another model** | **Pick and Align…**: click a face, edge or corner of this model, then one of another model. This model turns and moves so that they coincide, faces against each other, then moves on by **Offset**. With **Flush** ticked the faces point the same way. Esc cancels. |
| **Offset from another model's side** | Choose the other **Model**, an **Axis** and a **Side** (**− side**, **Middle** or **+ side**), type an **Offset** and press **Apply**. The model moves along that axis only, so that its side is at the other model's same side plus the offset. |

### Replacing a model with a new revision

The window has no command for this. The `model.replace` command of
[`oxcam-cli edit`](cli.md#edit) replaces a model's file with a revised one, and matches the
faces and edges your operations picked on the new file. Its result lists the picks that moved
and those it could not find.

## Units

A project has a **Display unit**, **Millimetres** or **Inches**, on the project's page in the
**Properties** panel. Values are shown and typed in that unit. A new project
starts with the **Default units** preference (see [Preferences](preferences.md#general)).
Changing the display unit does not change the size of anything.

## Opening a project in two places

While a project is open, OxCAM keeps a lock file next to it. See
[Opening a project in two places](main-window.md#opening-a-project-in-two-places).

## Where OxCAM keeps its files

Your libraries, your preferences and the caches are on your computer, outside any project.
[Libraries](libraries.md) describes the libraries themselves.

The libraries are in OxCAM's data folder:

| System | Data folder |
| --- | --- |
| Windows | `C:\Users\<your name>\OxCAM` |
| Linux | `~/.local/share/OxCAM/OxCAM` |
| macOS | `~/Library/Application Support/OxCAM/OxCAM` |

| Folder in it | What it holds |
| --- | --- |
| `tool-libraries` | New tool libraries (`.ocamtools`). A library you import stays where its file is. |
| `machines` | Your machines, one `.json` file each. |
| `posts` | Your posts, one `.js` file each, and your defaults for a post's options as `<post id>.defaults.json`. |
| `workholding` | Your workholding, one `.ocamhold` file each. |
| `fittings` | Your turret blocks and tailstock centres, one `.json` file each. |
| `snippets` | Your G-code snippets. A new folder starts with the examples. |
| `setup-sheets` | Your setup sheet generators, one `.js` file each. |

The caches are in OxCAM's cache folder. Both are safe to delete; OxCAM makes them again.

| System | Cache folder |
| --- | --- |
| Windows | `%LOCALAPPDATA%\OxCAM\OxCAM\cache` |
| Linux | `~/.cache/OxCAM/OxCAM` |
| macOS | `~/Library/Caches/OxCAM/OxCAM` |

| Folder in it | What it holds |
| --- | --- |
| `simulations` | Simulations of the setups you simulated. OxCAM keeps at most 4 GB and drops the ones used longest ago. |
| `step-meshes` | Meshes made from STEP parts, so machines and workholding load faster. |

Preferences, the recent projects, your keyboard shortcuts and the list of tool libraries are in
the file `OxCAM.ini` in the data folder on Windows, and in `~/.config/OxCAM/OxCAM.conf` on Linux.

Before 0.6.0 OxCAM kept them elsewhere on Windows: the libraries in `%APPDATA%\OxCAM\OxCAM` and the
settings in the registry. The first start of a newer version copies them to the data folder. The old
ones stay as they are, and after a successful copy OxCAM no longer uses them. If you had a folder of
your own called `OxCAM` in the same place, OxCAM leaves it alone and its data folder is
`C:\Users\<your name>\OxCAM files\OxCAM`.

OxCAM was called OpenCAM before. The first time OxCAM starts with no settings of its own, it
copies OpenCAM's settings, and the files of OpenCAM's data folder that it does not have yet.
OpenCAM's own settings and files stay as they are.
