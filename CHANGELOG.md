# Changelog

## Unreleased

### UX Improvements

- A setup's stock can be a model of the project (a casting, a forging, a blank machined
  elsewhere): the simulation and the toolpaths start from it, and a later setup with stock from
  an earlier setup carries on from what was left of it. Project files are now version 2
- Models can be placed against each other: align picked faces, edges or corners (with an
  offset), turn by 90° or a typed angle, or put a side at an offset from another model's side.
  The rotation shows and edits as numbers

## 0.2.0

Changes since [0.1.0](https://github.com/just-push-it/OxCAM/releases/tag/v0.1.0). Toolpaths in
projects saved by 0.1.0 are generated again and may cut differently: check them and dry-run
every program.

### UX Improvements

- Added a toolpath trail option in simulation
- Project tree now shows total setup run time and per-operation run time estimates
- Toolpath problems now display prominently at the top of the properties panel
- Workholding setup options have been reworked to be clearer in their meaning
- Operation properties are now organised in tabs
- Operation tool picker lists the project's tools, with the tool library one click away
- Tool libraries and the library editor are combined into one window
- Added a light / dark / system theme preference
- Added toolbar buttons for toolpath display (all, selected, hidden)
- F5 with an operation selected opens the simulation at that operation

### Toolpath Changes

- 2D contour and chamfer now have vertical lead-in/out arcs
- 3D finishing strategies now have lead-in/out arcs on their passes
- New 3D Roughing algorithm which eliminates over engagement, reduces generation time, usually
  reduces cycle time, and generates more consistent results
- Facing, 2D pocket, 2D contour and 2D trace now cut in a single pass unless "Multiple step
  downs" is turned on (operations in older projects keep stepping down)

### Fixes

- Regenerate Toolpaths now regenerates instead of reusing cached toolpaths and simulations
- Simulation's Part box now shows and hides the part
- Starting or opening a project while simulating no longer leaves the app stuck in simulation
  mode
