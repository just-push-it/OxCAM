# DL-0107: The side a machine's isometric view looks from

- **Status:** implemented
- **Module:** libs/machine (`IsometricSide`, `MachineOrientation::isometric`, machine file version 17), libs/view
  (`isometricView`, `ProjectScene::isometric`), apps/opencam-gui (`OcctView::setReferenceFrame`'s side and `isometricView`,
  the standard views, the machine library's "Isometric from", the workholding setup preview, the machine library preview)
- **Patent gate:** low (citation only): a choice between two fixed camera directions, made by the user. Nothing here makes a
  toolpath or changes the output.
- **Author(s):** OxCAM contributors

## Problem

The isometric view (Alt+7) always looked from the top, the front and the right of the machine as it stands (DL-0077). On some
machines the most useful view is from the top, the front and the left: the 4th axis or the tool changer is on the left, or that
is the side the operator usually sees it from. The maintainer asked for the machine to say which (#80).

## Approach

### What the file says

`orientation` in the machine file takes `isometric`: `"right"` (the default) or `"left"`. Without it a machine looks from the
right, so files from before version 17, and machines that do not say, look exactly as before. `"right"` is not written. Since the
field lives in `orientation`, a machine that says `"left"` also says its `up` and `front`; the machine library writes its
kinematics' standing with it when Up is "As its kinematics".

The side does not turn the world's axes (`worldAxes`): Top, Front, Right and the view cube are as before. It only chooses which
corner of the cube the isometric views look from.

### One helper

`view::isometricView(side, rear)` is the one place the isometric views are chosen:

| Side        | Isometric (Alt+7)  | Rear isometric (Alt+8) |
|-------------|--------------------|------------------------|
| Front right | `V3d_XposYnegZpos` | `V3d_XnegYposZpos`     |
| Front left  | `V3d_XnegYnegZpos` | `V3d_XposYposZpos`     |

The rear view is the corner diagonally opposite, as it was. `OcctView::setReferenceFrame` takes the side with the standing and
returns true when either changed; `OcctView::isometricView` gives the view's isometric view. It is used by:
- View > Standard Views > Isometric and Rear isometric (Alt+7, Alt+8), and so the double-click on a setup (#79), which triggers
  Alt+7;
- the view turned on a change of machine (another setup's, or the setup's machine changed), which now also turns when only the
  side changed;
- the view's first projection (front right: no machine yet);
- the workholding setup preview;
- the machine library's preview of a mill (as `lookFromWorld` with the side's sign on x) and the placement mode's frame.

The view cube is unchanged: its corners still give either view on a click. `render` (the command line and the agent tool) keeps
its named views, which say their own side.

### The editor

The machine library's Machine group has an "Isometric from" row under Stands: Front right or Front left. The preview turns at once.

## Sources

No sources: two of the view cube's corners.

## Correctness and tests

- `TurretTest`, "the side a machine's isometric view looks from": the default, front left written and read on a mill and a lathe,
  `"right"` read as the default, a version 16 file read as front right, another name refused.
- `gui.isometric_side` (VM), on the rotary project with a setup on the generic mill and one on a front-left copy of it: Alt+7 and
  Alt+8 on each, the view turned on switching to the left machine's setup, a double-click on each, and the two Alt+7 cameras
  mirrored across the front view.
