# Libraries

A library holds things you use in many projects: tools, machines, posts, workholding, lathe
fittings and G-code snippets. The libraries are on your computer, outside any project, and each
has its window in the **Libraries** menu.

## The libraries

| Menu entry | Holds | Kept as | Page |
|---|---|---|---|
| **Tool Libraries** | Tools, holders and cutting presets | `.ocamtools` files, as many as you like | [Tool library](tool-library.md) |
| **Machine Library** | Machines: kinematics, travels, limits, default post, CAD | one `.json` file per machine, in `machines` | [Machines](machines.md) |
| **Posts** | Post processors | one `.js` file per post, in `posts` | [Post processors](posts/README.md#managing-posts) |
| **Setup Sheets** | Setup sheet generators | one `.js` file per generator, in `setup-sheets` | [Setup sheets](setup-sheets/README.md#managing-generators) |
| **Workholding Library** | Vises and chucks made from STEP files | one `.ocamhold` file each, in `workholding` | [Stock and workholding](stock-and-workholding.md#the-workholding-library) |
| **Turret Blocks and Tailstock Centres** | The tooling blocks and centres of a lathe | one `.json` file each, in `fittings` | [Machines](machines.md) |
| **Snippet Library** | G-code templates for G-code inserts | one `.json` file per snippet, in `snippets` | [G-code inserts](operations/gcode-inserts.md#the-snippet-library) |

The folders are in OxCAM's data folder:
[Where OxCAM keeps its files](project-files.md#where-oxcam-keeps-its-files). The machine and
workholding libraries show their folder's path under the list, and **Open Folder** in
**Libraries > Posts** and **Libraries > Setup Sheets** opens that folder in the file manager.

Tool libraries work differently from the others. OxCAM keeps a list of library files, and a file
you import stays where it is, for example on a shared drive. Only a library made with
**New Library** goes in the data folder.

## What comes with OxCAM

| Library | Built in |
|---|---|
| Machines | Generic mills and lathes ([Built-in machines](machines.md#built-in-machines)) |
| Posts | Generic Fanuc-style posts and posts for some controls ([The built-in posts](posts/README.md#the-built-in-posts)) |
| Setup sheets | The default setup sheet generator ([Setup sheets](setup-sheets/README.md)) |
| Turret blocks and tailstock centres | Example blocks and centres, whose sizes are placeholders |
| Snippets | Three examples, written into your snippet folder when it is first made, so they are yours to change or delete |
| Tools | A sample metric library file in the install, which is not listed until you add it with **Import** |

Built-in machines, posts and fittings are read-only. To change one, make a copy of your own:
**Duplicate** in the machine library and in the fittings window, **Copy to My Posts...** in the
posts window.

### Show built-ins

Lists that mix your entries with the built-in ones have a **Show built-ins** tick, which is off
to begin with, so a list shows what is yours. Tick it to see the built-in entries as well. It is
in the machine library, in **Turret Blocks and Tailstock Centres** and next to **Post** in the
**Post process** dialog. A window opened on a built-in entry opens with it ticked.

The **Posts** window has no tick: it always shows its **Built in** group.

## What a project copies

A project keeps its own copy of what it uses from a library: the tools of its operations, the
machine of each setup, a post chosen from your library or from a file, the workholding, the
lathe fittings and the snippets of its G-code inserts. The project then opens and posts the same
on a computer that has none of your libraries.

Changing or deleting a library entry afterwards leaves the projects that copied it as they were.
Where the library's version has changed since, the project offers to take it:

| Copy | Where the update is offered |
|---|---|
| Post | **Update from library** under **Post** on the setup's page, and **Update from library...** in **Libraries > Posts** |
| Snippet | **Update from library** on the G-code insert's page |
| Machine | **Update** beside the machine on the setup's page ([Setups](setups.md)) |
| Workholding | **Update from library** in the setup's workholding window, under **Copied into this project** ([Stock and workholding](stock-and-workholding.md)) |
