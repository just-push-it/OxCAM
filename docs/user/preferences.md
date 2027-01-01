# Preferences

**Edit > Preferences** opens the **Preferences** window. It has six tabs: **General**,
**Keyboard Shortcuts**, **Toolbar**, **Operation Defaults**, **Colours** and **Inspection
Tolerances**. **OK** saves every tab and applies the changes; **Cancel** drops them.

Preferences belong to your user account on this computer and apply to every project. They are
not stored in a project. [Project files and saving](project-files.md#where-oxcam-keeps-its-files)
says where they are kept.

## General

| Preference | Choices | Default | What it changes |
| --- | --- | --- | --- |
| **Default units** | **Millimetres**, **Inches** | **Millimetres** | The display unit of new projects and the unit of new tools. A project keeps its own **Display unit** on its page in the **Properties** panel, so this does not change projects you already have. The **Operation Defaults** and **Inspection Tolerances** tabs and the **Workholding Library** with its wizard show lengths in this unit. |
| **Default tool library** | **(none)**, then each of your tool libraries | The library marked as default in the tool library window | The library listed first when you choose an operation's tool. Choosing **(none)** leaves the default as it is. **Libraries > Tool Libraries** manages the libraries: see [Tool library](tool-library.md). |
| **Language** | **System default**, then each language OxCAM has a translation for | **System default** | The language of the menus, dialogs and tooltips. **System default** follows the system's language. Takes effect the next time OxCAM starts. |
| **Theme** | **System (light or dark mode)**, **Light**, **Dark** | **System (light or dark mode)** | The colours of OxCAM's windows: as the system's light or dark mode, or always light or always dark. The 3D view keeps the colours of the **Colours** tab. Applies when you click **OK**. |
| **Orbit** | **Turntable**, **Free** | **Turntable** | How a left drag turns the 3D view. **Turntable** turns about the point under the cursor: dragging across turns about the view's up direction, dragging up or down tilts, no further than looking straight down or up, and up stays up. **Free** is a trackball about that point, which can tip the view over. |
| **Startup** | **Show the start hub when OxCAM starts** | On | Whether OxCAM opens on the start hub. The same setting as **Show this window when OxCAM starts** on the hub itself. **File > Start Hub** opens the hub at any time: see [The start hub](main-window.md#the-start-hub). |
| | **Check for a newer release when OxCAM starts** | On | See [The update check](#the-update-check). |
| **AI agents** | **Let AI agents connect to this window** | Off | Lets an AI agent on this computer work on the project open in the window. See [AI agents](ai-agents.md). |
| **Post editor** | A command | Empty | The program that **Open in External Editor** in **Libraries > Posts** opens a post's JavaScript file with. The file's path is added to the end of the command. Empty: Notepad on Windows and the default text editor on macOS; on Linux there is none, so type one, for example `gedit` or `code --wait`. See [Post processors](posts/README.md). |

### The update check

With **Check for a newer release when OxCAM starts** on, OxCAM asks GitHub for the version of
the newest release when it starts, at most once a day. Nothing about you or your projects is
sent. When a newer release is out, the status bar shows a link to its page, and so does the
start hub.

**Help > Check for Updates...** asks at any time, whatever the preference says, and tells you
the result: a newer release with the offer to open its page, that you have the newest one, or
why it could not find out.

The OxCAM from the Microsoft Store has neither the preference nor the daily check: the Store updates
it, and **Help > Check for Updates...** opens OxCAM's page there.

## Keyboard Shortcuts

The tab lists every command by menu, with its key in the **Shortcut** column.

| Control | What it does |
| --- | --- |
| **Search commands or shortcuts** | Shows only the commands whose name, menu or key contains what you type. |
| **Shortcut:** | The selected command's key. Click the field, then press the keys. |
| **None** | No shortcut for this command. |
| **Default** | Back to the built-in shortcut. If you had moved that key to another command, that command gives it up. |
| **Reset All** | Every command back to its built-in shortcut. |

A key in bold differs from the built-in one. When the key you press already runs another
command, OxCAM asks whether to use it for this one instead. ++esc++ cannot be given to a
command, because it stops picking in the view.

Commands that choose between options can share a key: the three **Toolpaths** display modes
with each other, and the eight standard views with each other. A shared key is marked ⟳ and
each press moves to the next of them. Give **Toolpaths: All Operations of the Setup** and
**Toolpaths: Hidden** one key and it toggles the toolpaths.

[Keyboard shortcuts](main-window.md#keyboard-shortcuts) lists the built-in keys.

## Toolbar

Pinned commands get a button on the toolbar, to the right of the **Toolpath Display** section,
in the order of the list.

**Commands** on the left lists every command by menu, and **Pinned to the toolbar** on the right
lists the pinned ones with their menu.

| Control | What it does |
| --- | --- |
| **Pin →** | Pins the command selected on the left. Double-clicking the command does the same. |
| **← Unpin** | Takes the selected command off the pinned list. Double-clicking it does the same. |
| **Move Up**, **Move Down** | Change the order of the buttons. |

## Operation Defaults

The values new operations of each type start with. Existing operations keep their values.

The list on the left has every operation type that has parameters. A type in bold has values of
your own. Select a type and set its values on the right; the fields are the operation's own
parameters, described with each operation in [Operations](operations.md). A field that does not
apply with the other values shown is greyed out, as on the operation's page.

A value of your own shows its label in bold. ↺ beside it goes back to the built-in value, or to
the tool's cutting preset where the preset sets it (step down, step over, ramp angle).
**Restore Built-in Values** does that for every value of the selected type.

When an operation is selected in the project tree, the tab opens on that operation's type.

Machining outside the machining boundary is no longer offered. Defaults of yours that machined
outside it lose the boundary, so new operations of those types start with none. OxCAM says
which types once, when it starts, in **Check these operation defaults**.

## Colours

The colours of the 3D view. Click a colour to choose another; ↺ goes back to the built-in one,
and **Restore Built-in Colours** resets them all. The new colours apply when you click **OK**.

| Group | Colour | Built-in |
| --- | --- | --- |
| **Model** | **Part** | `#B8BFCC` |
| | **Part under transparent stock** | `#7CD62E` |
| | **Fixtures** | `#6B809E` |
| **Stock** | **Remaining stock (simulation)** | `#C4B296` |
| | **Setup stock** | `#D9A659` |
| **Toolpaths** | **Rapid moves** | `#E64D40` |
| | **Cutting moves** | `#408CFF` |
| | **Plunges** | `#1F8A33` |
| | **Ramps and helixes** | `#33E6B3` |
| | **Lead-ins and lead-outs** | `#D959E6` |
| | **Links** | `#B37400` |
| | **Probe moves** | `#00D2D2` |
| **Selection** | **Selected faces and edges** | `#FF7300` |
| | **Under the cursor** | `#59CCFF` |
| | **An operation's geometry** | `#2BC46A` |
| **Background** | **Top** | `#4D5461` |
| | **Bottom** | `#14171C` |

**Part under transparent stock** is the part's colour while transparent stock is shown over
it (**View > Transparent Stock**). **Remaining stock (simulation)** is the uncut material in the
simulation and the in-process stock. **Setup stock** is the setup's stock, drawn see-through.
The background is a gradient from **Top** to **Bottom**.

## Inspection Tolerances

The tolerance a new **Diameter**, **Radius**, **Distance** or **Angle** starts with in an
[inspection plan](inspections.md#the-plan): **±**, or **+/−** with an **Upper** and a **Lower**
deviation. Each is ±0 until you set it. Lengths are in the **Default
units**, angles in degrees. Characteristics already in a plan keep their tolerances.
