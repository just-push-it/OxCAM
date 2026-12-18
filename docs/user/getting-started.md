# Getting started

## Install

Download the archive for your system from
[GitHub Releases](https://github.com/just-push-it/OxCAM/releases), unpack it and run
`bin/oxcam-gui`. The archive has the program, the command-line `oxcam-cli`, the built-in posts
and tool libraries.

On Linux, OxCAM needs OpenGL and X11 (`libGL.so.1` and `libX11.so.6`; on Debian and Ubuntu, the
`libgl1` and `libx11-6` packages).

## Open a model

OxCAM starts with its start hub. **Import STEP model** makes a new project from a STEP file
(AP203, AP214 or AP242). In a project, **File > Import STEP** (++ctrl+i++) adds a model.

Save the project with **File > Save** (++ctrl+s++). A project is one `.ocam` file, with its models
in it.

## Make a setup

**Setup > Add Setup** adds a setup for the selected model. Its page sets the machine, the stock
and the work coordinate system (WCS).

## Add an operation

**Setup > Add Operation** lists the operations by kind. The operation's page has tabs:

- **Cutting:** its tool and cutting preset. Speeds and feeds come from the preset, and you can
  change them for the operation. OxCAM never fills in a speed or a feed: one left at 0 stops the
  toolpath from being generated, with a message naming it.
- **Geometry:** what it machines, picked on the model in the 3D view, for operations that need
  it.
- **Heights** and **Settings:** where it cuts and how.

A numeric field also takes a formula, such as `#tool_diameter * 0.4`: see
[Formulas and variables](formulas.md).

## Generate the toolpaths

OxCAM generates an operation's toolpath in the background whenever the operation or anything it
depends on changes, and shows it in the 3D view. **Setup > Regenerate Toolpaths** generates the
setup's toolpaths again.

## Simulate

**Setup > Simulate** (++f5++) simulates the setup's toolpaths on the stock and shows the result
in the simulation panel (**View > Simulation Panel**), paused. With one of the setup's operations
selected, it shows the stock where that operation starts. The play button (++space++) plays the
toolpaths.

## Post

**Setup > Post Process** (++ctrl+p++) writes the setup's G-code program. Choose the post
processor for your machine's control and its options, then **Post**. See
[Post processors](posts/README.md).
