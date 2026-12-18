# OxCAM

OxCAM is a clean-room, open-source CAM program: it turns a STEP model into toolpaths and G-code
for milling machines and lathes, with stock simulation and collision checks along the way.

!!! warning "Dry-run every program"
    The G-code has not been validated on a physical controller yet. Dry-run every program on
    your machine before you cut.

- [Getting started](getting-started.md): from a model to a G-code program.
- [The main window](main-window.md): the project tree, the 3D view, menus, keyboard shortcuts
  and preferences.
- [Setups](setups.md), [Machines](machines.md) and
  [Stock and workholding](stock-and-workholding.md): the machine, the WCS, the stock and the
  vise or chuck that holds it.
- [Tool library](tool-library.md): tools, holders and cutting presets.
- [Operations](operations.md): the tabs every operation shares, then a page per group:
  [2D milling](operations/milling-2d.md), [holes](operations/holes.md),
  [3D milling](operations/milling-3d.md), [4th axis and multi-axis](operations/multi-axis.md),
  [turning and live tools](operations/turning.md), [probing](operations/probing.md) and
  [G-code inserts](operations/gcode-inserts.md).
- [Keep-outs and collisions](keep-outs.md) and [Simulation](simulation.md): what OxCAM checks
  before you cut.
- [Formulas and variables](formulas.md): fields worked out from the tool, the cutting values and
  your own variables.
- [Post processors](posts/README.md): how posting works, and how to write a post for your
  machine.
- [Setup sheets](setup-sheets/README.md): exporting a sheet for the shop floor, and writing your
  own generator.
- [Troubleshooting](troubleshooting.md): what the common messages mean and what to do.

The source, the releases and the issue tracker are on
[GitHub](https://github.com/just-push-it/OxCAM). Questions, ideas and show-and-tell: the
[OxCAM Discord server](https://discord.gg/kUUKaJesYF).
