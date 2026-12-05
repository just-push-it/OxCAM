# DL-0100: Workholding standing along any WCS axis (a chuck on a 4th axis)

- **Status:** implemented
- **Module:** libs/document (`SetupWorkholding::up`, `holdingFrame`, `snappedWcsAxis`,
  `poseWorkholding`, `posedForSetup`, `workholdingUpOn`, the multi-axis fixture check in
  `generateToolpath`), apps/opencam-gui (setup page workholding, placement dialog, wizard wording)
- **Patent gate:** low (citation only). Signed axis permutations and the bounding box of a box
  under them.
- **Author(s):** OxCAM contributors

## Problem

A setup's workholding (DL-0035) was posed upright in the WCS: the template's up (its jaw tops,
a chuck's front) along WCS Z, turned about Z by 0, 90, 180 or 270 degrees. That is a vise or a
chuck on a mill's table. A 4th axis holds the work differently: a chuck bolted to the faceplate
faces along the A axis, so its axis and the bar lie along machine X, and the work turns with A
(issue #60). On 4th-axis machines the WCS X is the A axis (`rotaryStockRadius` wants the bar on
WCS X), so the chuck must face along WCS X with the WCS Z still up, under the spindle; no WCS
orientation did that.

The same holds of a chuck on a rotary about Y, or on a 5-axis trunnion's table: the workholding
sits on a face of a machine part and stands out of that face, wherever the WCS points. The
fix must therefore be general: say along which WCS axis the workholding stands, and let the
machine face it is mounted on say so.

## Approach

**The up.** `SetupWorkholding::up` is one of the six WCS axes (+X, -X, +Y, -Y, +Z, -Z), +Z by
default (and in files that do not name it: `"up": "+x"` in the project, written only when it is
not +Z). `holdingFrame(up)` is the frame the template is posed in: its Z is `up`, its X is WCS X
(WCS Y when `up` lies along X), its Y their cross product. The rotation (0, 90, 180, 270) turns
about `up`.

**The pose.** `poseWorkholding` maps the stock's WCS box into the holding frame, poses the
template upright there exactly as before (the vise, plate, dovetail and chuck rules of DL-0035
unchanged), and turns the result (template, members, mount) back into the WCS. The frame is a
signed permutation of the axes, so the stock's box maps to a box exactly: no corner of it is lost
or grown. With `up` = +Z the frame is the identity and nothing changes. `posedForSetup` clips the
stock's mesh to the grip slab in the same frame, so a stepped bar is gripped on its step along
any axis.

**From the face.** In the placement dialog (DL-0037), with the work placed by its workholding's
mount, clicking a flat face of the machine also turns the workholding out of that face:
`workholdingUpOn` takes the face's outward normal on the machine at zero, takes it into the WCS
through the placement (`projectOnMachine` and the setup's WCS), and snaps it to the nearest WCS
axis within 3 degrees (`snappedWcsAxis`). A face that is not square to a WCS axis leaves the up
as it was, and the dialog says so. The setup page names the up ("Chuck faces" for chucks, "Up
along" otherwise) and the jaw directions follow it. Lathes keep +Z: it is their spindle axis.

**Turning with A.** Nothing new is needed for the work to turn: the workholding is placed in the
WCS, the WCS is carried by the A axis (DL-0037), and the simulation already checks the tool
against the workholding in the WCS. The check that a chuck is where A turns it is new:
`posedForSetup` warns when the chuck's axis is parallel to the innermost rotary axis carrying the
work (`machine::rotaryLineOf`) but 0.01 mm or more off its line, so the stock would not turn
about its own axis. The cure is the one the message names: centre the stock on the A axis, or
place the work by its workholding.

**Wrapped toolpaths keep clear.** Rotary pocketing and contouring (and every multi-axis
toolpath) cannot be clipped or lifted around the fixtures the way 3-axis toolpaths are, and
used to pass with a warning. A chuck on the A axis sits right where these toolpaths reach, so
they are now checked like the simulation checks them: `sim::checkFixtures` of the tool and
holder along the toolpath (cycles expanded) against the setup's fixture and workholding bodies,
in the operation frame, with the setup's fixture clearance. A toolpath that comes within the
clearance was refused, naming the body, where and the move, and how to keep clear (the operation's
selection or its range along the rotary axis, or a smaller clearance). This changed what is
generated, so `kToolpathRevision` is 33. Since DL-0106 it is generated instead, with every place
kept (the move range, the tool part and body, how close, and whether it only comes within the
clearance or touches), shown in the operation's page and the 3D view with links into the
simulation; a contact is not posted, a place within the clearance only is a warning.

## Sources

- C. Ericson, *Real-Time Collision Detection*, Morgan Kaufmann, 2005 (bounding boxes under
  rotation, 4.2.6).

## Deviations from sources

None: an axis permutation is the case where the transformed box is exact.

## Correctness and tests

`tests/unit/document/WorkholdingTest.cpp`:

- the up round-trips in the project (`-x`), is absent by default, passes the schema, and an
  unknown name or an off-axis up is refused (reading and validation);
- `holdingFrame` is right-handed with Z = up for all six axes; `snappedWcsAxis` snaps within 3
  degrees and refuses beyond;
- the chuck and collet templates posed along each of the six axes are the upright pose turned
  by the frame, with the +X and -X numbers checked by hand (the jaw front, a jaw's position
  with rotations 0 and 90);
- on `rotary_project.ocam` with a chuck facing +X: the chuck grips the Ø40 bar at its -X end,
  a rotary pocket that reaches into the chuck keeps its places on the jaws (refused until
  DL-0106) and is not posted, the same
  pocket on a bar 60 mm longer pulled out of the chuck generates and simulates with no fixture
  collisions, a bar 2 mm off the A axis gets the "2.000 mm off the A axis" warning, and the same
  chuck standing on the table (+Z) gets none.

The GUI check `--workholding-axis-test` (`tests/gui`, ctest `gui.workholding_axis`) sets the
setup page's "Chuck faces" on a 4th-axis project and checks the pose and the jaw labels follow it.

## Known limitations

- **Along WCS axes only.** A workholding stands along one of the six WCS axes; a face of the
  machine at another angle to the WCS (a tilted trunnion at an arbitrary angle, a WCS turned by
  a non-right angle) is not snapped, and the up is set on the setup page instead.
- **Lathes keep +Z.** A lathe's chuck faces along its spindle, the WCS Z.
- **A machine face is not a datum.** The up is worked out once, when the face is clicked; moving
  the face's part later (another machine model) does not turn the workholding again.
