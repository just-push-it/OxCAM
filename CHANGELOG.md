# Changelog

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
- Fixed size stock is positioned from its centre or a side (left/right, front/back, top/bottom;
  a cylinder's or tube's ends) by an offset from the same side of the part, instead of Base
  X/Y/Z, and the setup page shows the stock beyond the part on each side. Projects with Base
  X/Y/Z open with the stock where it was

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
