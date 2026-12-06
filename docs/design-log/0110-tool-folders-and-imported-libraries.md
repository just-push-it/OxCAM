# DL-0110: Folders in tool libraries, tools without a number, and importing exported libraries

- **Status:** implemented
- **Module:** libs/tooling (`Tool::folder`, `ToolLibrary::folders`, `ToolNumbers`,
  `importFusionTools`, `addImported`), libs/document (`toollib.set`, `saveLibraryChange`),
  apps/opencam-gui (`ToolLibraryDialog`), `schemas/toollib.v2.schema.json`
- **Patent gate:** low. Reading a data file and sorting tools into folders are bookkeeping;
  no machining method is involved.
- **Author(s):** OxCAM contributors

## Problem

A user who comes from another CAM program has a tool library there: tens to hundreds of tools
with their holders and cutting data, kept in groups. Typing them in again is hours of work and a
source of mistakes in speeds and feeds. Three things were in the way:

1. OxCAM could not read such a library.
2. A tool library was one flat list. The groups (carbide drills, taps, tools for steel) had
   nowhere to go.
3. Every tool of a library needed a number of its own. In such a library many tools have
   number 1 or none: the number is given when a tool goes into a machine for a job, so it
   belongs to the project.

## Approach

### Folders

A tool has a `folder`: the names of the folders it is in, joined by `/` (`Drills/Carbide`);
empty is the library's top level. The library lists its folders (`ToolLibrary::folders`) so
that an empty folder is kept; the list is normalized on load (trimmed names, each folder's
parents present, sorted). `moveFolder` renames or moves a folder with what is in it;
`removeFolder` removes a folder and leaves its tools in the folder it was in. Holders are not in
folders: tools refer to them from any folder.

The tool library window shows the folders beside the tool list, with the number of tools in
each. A click shows a folder's tools and those of the folders in it; the other filters apply
on top (`ToolFilter::folder`). The **Folder** button makes, renames and deletes folders and
moves the selected tools into one. A new tool goes into the folder shown. The folder list is
hidden while a library has no folder. A project's tools have no folders: a tool copied into a
project leaves its folder behind.

In the file, a tool has an optional `folder` and the library an optional `folders`; both are
left out when empty, so a library without folders is written as before. The schema lists its
properties, so a build from before this entry refuses a file that uses them.

For the tool-library commands a tool's folder is its field `folder` (`toollib.add` and
`toollib.set` make a folder the library does not have yet), and `toollib.set` with neither a
tool nor a holder takes `folders`, the library's list; a folder with tools in it stays on it.
The window's save sends the list that way after the tools.

### Tools without a number

`ToolLibrary::validate` takes `ToolNumbers`. `Required` (a project's tools) is the rule as it
was: each tool has its own number, 1 or more, because the program calls tools by number.
`Optional` (a library file) accepts 0, which means none yet, and tools that share a number.
The tool-library commands follow: `toollib.add` takes number 0, and a number another tool has
is accepted (it was refused). `T<number>` then names a tool only while one tool has that number.
The check of the number moved from `Tool::validate` to the library, so a tool without a number
still has a profile and a preview.

A tool copied into a project gets the project's next free number when it has none or the
project has its number already (the tool library window, `tool.add_from_library`). In the
library window the number field starts at **None**, and the list shows no number for such a
tool.

### Importing

`importFusionTools` reads a tool library that Autodesk Fusion exported as JSON, and
`addImported` adds the result to a library, the tools of each file in a folder named after the
file. The window's **Import...** takes several files at once and then says what was imported
and lists the import's notes.

The rules of the import:

- **Every value is taken as the file states it.** A value the file does not give stays 0. No
  speed, feed, depth or length is made up (ADR-0004). The user sets what is missing where the
  tool is edited, and generating refuses a zero that cannot work, as for any tool.
- **A tool of a type OxCAM does not have is left out**, with a note, not turned into something
  close to it.
- **Each change and each problem is a note** the user reads after the import: tools left out,
  a type imported as another, values in the file that disagree with each other, and the
  problems `Tool::validate` finds in an imported tool (it is imported anyway, to be corrected).
- **Tools, presets and holders keep the ids of the file**, so importing a file again adds
  nothing twice: a tool whose id the library has is left as it is.

The file is a JSON object with a list `data`. Each entry has a `type`, a `unit` (`millimeters`
or `inches`, which every length, feed and speed of the entry is in) and a `description`.

| In the file | In OxCAM |
|---|---|
| `description`, `vendor`, `product-id`, `product-link`, `BMC` | name, vendor, part number, product link, material |
| `post-process.number`, `post-process.comment` | tool number (0 or absent: none), comment |
| `geometry.DC`, `LCF`, `OAL`, `SFDM`, `NOF` | diameter, flute length, overall length, shank diameter, flutes |
| `geometry.LB` | stickout (the length below the holder) |
| `geometry.RE`, `SIG`, `TP`, `tip-diameter` | corner radius, point angle (included), thread pitch, tip diameter |
| `geometry.TA` (a chamfer mill's angle from its axis) | point angle = 2 × TA |
| `geometry.shoulder-diameter`, `shoulder-length`, where narrower than the cutter and longer than the flutes | neck diameter and length |
| `holder` (inside a tool) or an entry of type `holder`: `segments` with `height`, `lower-diameter`, `upper-diameter` | a milling holder; its outline is the segments stacked from the tool's side up to the gauge line |
| preset `name`, `v_c` (m/min or ft/min), `f_z` | name, cutting speed, feed per tooth |
| preset `stepdown` / `stepover`, when `use-stepdown` / `use-stepover` | axial and radial depth |
| preset `ramp-angle`, `v_f_plunge`, `v_f_ramp`, `v_f_leadIn` | ramp angle, plunge, ramp and lead feeds |
| preset `tool-coolant`: `flood`, `air`, `tool` | flood, air, through the tool; any other value: off, with a note |

| Type in the file | Tool type |
|---|---|
| `flat end mill`, `ball end mill`, `drill`, `chamfer mill`, `thread mill` | the same |
| `bull nose end mill` | bull nose end mill; with no corner radius, a flat end mill (note) |
| `tap right hand` | tap |
| `slot mill` | slot cutter |
| `lollipop mill` | lollipop |
| `counter sink` | chamfer mill with its point angle and tip diameter (note): the same cone |
| `face mill` with `TA` 0 | bull nose or flat end mill (note): the same cylinder |
| `face mill` with a leaning edge (`TA` > 0), `dovetail mill`, `probe`, any other | left out (note) |

**Speeds and feeds.** OxCAM keeps a preset's cutting speed and feed per tooth and shows the
spindle speed (`vc / (π D)`) and the feed rate (`fz × flutes × n`) beside them. The file gives
all four (`v_c`, `n`, `f_z`, `v_f`). The import takes `v_c` and `f_z`, and adds a note when the
spindle speed or feed rate that OxCAM will show differs from the file's `n` or `v_f` by more
than 0.1 %. Where the file gives only `n` or only `v_f`, the same speed or feed is imported as
`v_c` or `f_z`.

**A drill's feed.** OxCAM drills at the feed rate `fz × flutes × n`. The file gives a drill's
feed per revolution (`f_n`) or as its plunge feed rate (`v_f_plunge`), and no `f_z`. The import
sets the feed per tooth to `f_n / flutes`, or to `v_f_plunge / (flutes × n)`: the feed rate
shown is the one the file states. A note counts the presets this was done for.

**A slot cutter's or lollipop's neck.** These always have a neck here. Where the file's
shoulder ends with the head and has the shank's diameter (a saw on its arbor, a T-slot cutter),
the shank is the neck: neck diameter = the shank's, neck length = the overall length, which is
the same shape.

**A thread mill for a range of pitches** has `TPN` and `TPX` (the smallest and largest pitch)
and no `TP`. No pitch is picked: the pitch stays 0 and a note asks for it.

**Holders.** The file repeats a holder inside every tool that uses it. Holders with the same
id and outline are one holder. A holder with an id already seen and another outline is another
holder and gets a new id.

Not imported: the file's expressions (the formulas behind the values; the values are used),
a preset's material filter and its list of operations, the ramp spindle speed, the retract and
transition feeds, the lead-out feed (leads have one feed here; a note when it differs from the
lead-in feed), `post-process.live` (on for every tool in the files read; here it means a driven
tool on a lathe), length and diameter offset numbers, a tool's grade.

## Sources

- The mapping was read from the names and values of tool libraries that the maintainer
  exported from their own copy of the program (12 files, 141 entries, format `version` 37),
  under [IP-POLICY.md](../ip/IP-POLICY.md), "Importing a user's own data". No documentation,
  source code or other material of the program's vendor was used, and those files are not in
  the repository.
- The meaning of each short symbol was read from the files themselves: beside `geometry`, an
  entry has `expressions` whose names say what a value is (`tool_diameter` beside `DC`,
  `tool_fluteLength` beside `LCF`, `tool_shaftDiameter` beside `SFDM`, `tool_bodyLength` beside
  `LB`, `tool_tipAngle` beside `SIG`, `tool_taperAngle` beside `TA`), and the tools' own names
  state their sizes and angles. Several of the symbols (`DC`, `LCF`, `OAL`, `NOF`, `RE`, `SIG`,
  `TP`, `LB`) are also property symbols of ISO 13399, *Cutting tool data representation and
  exchange*.
- Units: the files' cutting speeds match `π × DC × n` in m/min for millimetre tools and in
  ft/min for inch tools, and their feed rates match `f_z × NOF × n`, in every preset read.

## Deviations from sources

None: there is no method here to deviate from.

## Correctness and tests

`tests/unit/tooling/FusionImportTest.cpp`, on documents written by hand with made-up tools:

- an end mill with a holder and a preset comes across value for value, and the spindle speed
  and feed rate OxCAM shows are the file's;
- inch tools convert lengths, ft/min and in/min; a value the file does not give stays 0;
- a drill's feed per revolution and plunge feed give the stated feed rate;
- each type maps as in the table, the types without a counterpart are left out with a note;
- values that disagree in the file produce notes;
- holders are shared by id and outline; an unreadable outline imports the tool without it;
- importing twice adds nothing twice, and an imported library round-trips through the
  library file format;
- documents that are not such a library are refused; entries and values of the wrong kind do
  not crash the reader.

`tests/unit/tooling/LibraryIoTest.cpp`: folders in the file, moving and removing folders, the
folder filter, and tool numbers under `ToolNumbers::Required` and `Optional`.

`tests/unit/document/ItemCommandsTest.cpp`: the window's save of a library with folders, shared
numbers and tools without one, saved again after folders were renamed, removed and added; the
commands' `folder` and `folders`.

`gui.tool_folders` (`tests/gui/ToolFoldersCheck.cpp`) drives the window: two files imported
into two folders, the tool left out noted, a folder's tools listed, a second import adding
nothing, a folder made in a folder and a tool moved into it, a new tool in the folder shown,
and the result saved and read back.

## Known limitations

- Only the tool types and value names found in the files read are imported. Turning tools,
  left-hand taps and other types are left out with a note until a file that has them is read.
- Face mills with a leaning edge, dovetail cutters and probes are left out: OxCAM has no such
  tool type (a probe's stylus is not in the file).
- A tool the library already has is not updated from a newer export of it.
- Folders are not shown in the tool pickers of operations, and holders have no folders.
