# DL-0108: Front and Back limits along the rotary axis

- **Status:** implemented
- **Module:** libs/document (`LimitRef`, `LimitEnd`, `LimitSetting`, `OperationLimits`,
  `newOperationLimits`, `operationLimits`, `limitsIn`, project file `limits`), libs/strategies
  (`RotaryPocketParams::stopAtXMin/Max`, `RotaryContourParams::xMin/xMax/stopAtXMin/Max`,
  `checkAxialStops`), libs/view (`Scene::setLimitRings`), apps/opencam-gui (`PropertyPanel`
  Heights tab)
- **Patent gate:** low. Limits of a cut along an axis, measured from the work or the workholding,
  are common CAM practice; nothing here follows a particular product's design.
- **Author(s):** OxCAM contributors

## Problem

A wrapped pocket (DL-0074), a wrapped contour (DL-0084) and a 5-axis finish on a rotary axis cut
over the part's whole length. Nothing kept them off the chuck, a 4th axis's faceplate or a
tailstock, and nothing let the user cut only part of the length, such as one groove of two. The
heights limit a cut radially; nothing limited it along the axis.

## Approach

**Two limits, set like the heights.** Every `rotary_pocket`, `rotary_contour` and
`multiaxis_finish` operation has a **Front** and a **Back** limit (`Operation::limits`). Each is a
reference plus an offset, with Pick, on the operation's Heights tab under "Limits along the rotary
axis". The references are the part's front or back end, the stock's front or back end, the
workholding's face, WCS zero, and a picked face or edge (its centroid along the axis).

**Naming: the Back is the workholding's end.** The Back is where the work is held: the chuck, the
faceplate, the 4th axis's vise. The Front is the free end, towards the tailstock. The issue
first called the chuck end the Front; it was settled the other way, so that the Back default can
be "the workholding's face", the side the tool must never reach.

**Which way is the Front.** The axis is WCS X on a mill (the A axis) and WCS Z on a lathe (the
C axis; the live tool's wrapped frame swaps X and Z, DL-0074). When the setup's workholding
stands along the axis, its up (given along the stock's axes, DL-0103, and read in the WCS) points
from the workholding to the Front; otherwise the Front is
up the axis (+X, +Z) and the Back at the lower end. The rows are labelled with the direction:
"Front (+X)", "Back (−X)".

**The sign of the offset.** An offset goes into the range: the Front's towards the Back, the
Back's towards the Front. A positive offset always shortens the cut and a negative one lengthens
it, whichever way the work faces, as a positive height offset goes into the stock's free side.
The Front must end up in front of the Back, or generation refuses, naming both values and the
Heights tab.

**The limit is where the tool's edge stops.** A limit is not where the tool's centre goes: a Stop
at X 35 with a 6 mm mill keeps every move's centre at X 38 or more, so nothing of the tool
crosses X 35.

**Open or Stop, per limit.** Before this, both strategies treated the part's ends as open: past
the end of the part there is only air, so a pocket clears out over the end and a slot's floor
runs out by the tool's diameter (DL-0084). A hard stop at the tool's edge would change every
existing toolpath. So each limit has an end:

- **Open** lets the tool run out past the limit. At or beyond the part's end this is exactly the
  behaviour before. Inside the part, an open limit is treated as if the part ended there: the
  pocket clears over it as over the end, and a slot's floor is cut at the limit and runs out past
  it by the same distance as at an open end.
- **Stop** keeps the tool's edge inside the limit. The pocket's free space ends one radius inside
  it (less a negative stock to leave), and the contour's passes are clipped to one radius inside.
  A lead, ramp or link that would still cross a stop is not moved: the strategy refuses, saying
  how far past which limit the tool would go, so that what is cut is what was set.

**Defaults.** An operation without limits in its file (every project before this) gets the
part's front and back ends, Open, offset 0: the toolpaths are the same to the last bit, and
`kToolpathRevision` is not bumped. These are also what `OperationLimits{}` is, and default limits
are not written to the file. A *new* rotary operation (`newOperationLimits`) keeps the Front at
the part's front, Open, and puts the Back at a Stop: the setup's fixture clearance in front of
the workholding's face when the setup has workholding, else at the back of the stock. Old files
are not moved to the new default because that would change their toolpaths when reopened.

**The workholding's face** is the farthest point of the workholding's colliding parts (jaws
included) along its up, in the WCS. It refuses when the setup has no workholding, or the
workholding's up does not lie along the rotary axis.

**5-axis finish.** The limits become a rectangular boundary of the pattern (the ball's centre
between them; on a Stop, one radius inside), added only when they differ from the part's length,
so the default toolpath is unchanged. The boundary holds the ball's centre; a tilted shank can
still lean past a stop, which the simulation shows.

**The lathe's live tool.** Wrapped pockets and contours on a lathe take the limits along WCS Z
the same way; the frame's x is the WCS z.

**Shown in the view.** While the Heights tab is open, each limit is drawn as a ring around the
axis at the stock's radius plus 3 mm, with its name: in the rapid colour for a Stop, the link
colour for Open. The tab also shows where they come to ("Front at X…, Back at X…") or the reason
they cannot be used, in red.

**Project file.** `"limits": {"front": {"from", "offset", "end", "shape"?}, "back": {…}}` next to
the heights, only when not the default; a missing `front` or `back` is the default one.
Removing a model resets a limit picked on it to the part's end, as the heights do.

## Rejected

- **Stop everywhere, bump the revision.** Every rotary toolpath would cut differently and lose
  the run-out a slot's end needs to come out clean.
- **One global choice.** A part held at the Back and free at the Front wants a Stop at the Back
  and an Open Front: the choice is per limit.
- **Moving leads and links to fit.** That would cut something the user did not set; refusing
  shows the problem where it is set.
