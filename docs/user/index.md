# OxCAM

OxCAM is a clean-room, open-source CAM program. It turns a STEP model into toolpaths and G-code
for milling machines and lathes, simulates the stock and checks for collisions along the way.

!!! warning "Dry-run every program"
    The G-code has not been validated on a physical controller yet. Dry-run every program on
    your machine before you cut.

New to OxCAM? [Getting started](getting-started.md) takes one part from a model to a G-code
program.

| Page | What it covers |
| --- | --- |
| [The main window](main-window.md) | The project tree, the 3D view, the toolbar, every menu, the sketch editor and the keyboard shortcuts. |
| [Project files and saving](project-files.md) | What a project file holds, saving, importing models, and where OxCAM keeps its files. |
| [Preferences](preferences.md) | Units, language, theme, shortcuts, the toolbar, operation defaults and colours. |
| [Setups](setups.md) | A clamping of the part: its machine, its WCS and its operations. |
| [Machines](machines.md) | The built-in machines and making your own. |
| [Stock and workholding](stock-and-workholding.md) | The stock, and the vise, chuck or fixtures that hold it. |
| [Keep-outs and collisions](keep-outs.md) | What OxCAM keeps the tool clear of when it generates a toolpath. |
| [Tool library](tool-library.md) | Tools, holders and cutting presets. |
| [Libraries](libraries.md) | What each library holds, where it is kept and what a project copies. |
| [Operations](operations.md) | The tabs every operation shares. Each group has its own page: [2D milling](operations/milling-2d.md), [holes](operations/holes.md), [3D milling](operations/milling-3d.md), [4th axis and multi-axis](operations/multi-axis.md), [turning and live tools](operations/turning.md), [probing](operations/probing.md) and [G-code inserts](operations/gcode-inserts.md). |
| [Formulas and variables](formulas.md) | Fields worked out from the tool, the cutting values and your own variables. |
| [Simulation](simulation.md) | Cutting the stock with the toolpaths and checking every move for collisions. |
| [Posting a program](posting.md) | Posting a setup from the window: the post, its options and the program. |
| [Post processors](posts/README.md) | How posting works, the built-in posts, and how to write a post for your machine. |
| [Setup sheets](setup-sheets/README.md) | Exporting a sheet for the shop floor, and writing your own generator. |
| [Inspections](inspections.md) | An inspection plan of the part, and recording the measured parts against it. |
| [The command line](cli.md) | `oxcam-cli`: posting, simulating, querying and editing projects without the window. |
| [AI agents](ai-agents.md) | Letting an AI agent work on a project, in the window or on files. |
| [Troubleshooting](troubleshooting.md) | What the common messages mean and what to do. |

The source, the releases and the issue tracker are on
[GitHub](https://github.com/just-push-it/OxCAM). For questions, ideas and show-and-tell there is
the [OxCAM Discord server](https://discord.gg/kUUKaJesYF).
