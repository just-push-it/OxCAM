# DL-0109: Open contours

- **Status:** implemented
- **Module:** libs/document (`ShapeRef::contour`, `ShapeRef::reverse`, `GeometrySide::Left` and
  `Right`, `contourChain`, `automaticContourSide`, project file version 3), libs/strategies
  (`OpenContour`, `openContour`, `chamferOpen`), apps/opencam-gui (`PropertyPanel` pick bar)
- **Patent gate:** low. Cutting beside an open chain of edges, on one side of it, with leads at
  its ends, is common CAM practice; nothing here follows a particular product's design.
- **Author(s):** OxCAM contributors

## Problem

A 2D contour and a chamfer took only closed outlines: a loop of edges or a face (DL-0008,
DL-0014). Many cuts follow part of an outline: one wall of a pocket open at one side, the edge of
a step, a chamfer along one side of a plate. The edges picked for such a cut were joined into
closed loops with the others, or refused. And an operation's geometry was a flat list of faces
and edges: nothing said which edges belonged together, so two separate runs of edges could not
be told apart from one (#112).

## Approach

**A contour's edges are numbered together.** `ShapeRef::contour` gives each picked edge the
number of the contour it belongs to: edges with the same number make one contour, open or closed,
in the order they were picked. Faces, and edges from earlier files, have 0 and are chained into
closed loops with the other unnumbered edges, as before. The geometry stays a flat list, so the
places that read it unchanged keep working, and an operation without numbered contours cuts
exactly as it did (no `kToolpathRevision` bump).

**Chaining.** The edges of one numbered contour are chained in the setup's WCS seen along its Z
(`cad::edgeChains`). They must make exactly one chain; if not (edges that do not meet end to end,
or one along the tool axis), generating stops with "the edges of a contour do not join end to
end into one contour (or run along the tool axis): pick it again". A chain that closes is a
closed contour like a loop. An open one is put in a fixed direction, from its end with the lower
X (then the lower Y), so a side named in the file does not depend on the order the edges were
picked.

**The side of an open contour.** Left or right of the chain, looking along it in that fixed
direction (`GeometrySide::Left`, `Right`). Left unset, it is the side with no material:
`automaticContourSide` looks a little way off the chain's middle on either side, at the same
height, and takes the side outside the part, as the automatic side of a closed contour does.
**Flip** sets the other side; **Reverse** (`ShapeRef::reverse`) runs the cut from the other end.

**The cut** (`strategies::openContour`). Each pass is the chain offset to its side by the tool's
radius, the stock to leave and the pass's distance (`traceOffset`), arc-fitted. The direction of
travel comes from climb or conventional and the side: climb keeps the material on the tool's
right, so with the tool on the chain's left it runs along the chain, and against it on the right.
Reverse turns that round. Passes, step-downs, the spring pass and compensation in the control
(G41/G42, path on the chain) work as on a closed contour. Holding tabs are for closed outlines: an
open contour with tabs set warns and cuts without them.

**Leads at its ends.** A closed contour enters and leaves at one point; an open one enters at
its start and leaves at its end. The lead-in and lead-out are fitted there with the operation's
lead settings and feeds (ADR-0004: their own values), and must stay at least the pass's distance
from the chain (they turn off into the air side); a lead that does not fit is refused as on a
closed contour. Between passes the tool retracts and goes back to the start.

**A chamfer along an open contour** (`chamferOpen`) is the same cut with the chamfer's tool
position, at the edge's height. Its simulation zone is a band the chamfer's width either side
of the chain.

**The machining boundary stays closed.** A boundary encloses an area: with selected contours
(`GeometryUse::Contours`, DL-0103) an open numbered contour is refused with "an open contour does
not enclose an area: the machining boundary takes closed contours and faces; remove the open
one".

**Rotary contours** group a wrapped selection by contour number too, so separate runs on the
cylinder stay separate.

**Picking: the pick bar.** While an operation's geometry is being picked, a bar under its list
says what a click takes, as the operation accepts: **Closed contour** (an edge's whole outline,
or a face), **Open contour**, **Single edge** (that edge alone, an open contour of its own) and
**Face**. A machining boundary offers Closed contour and Face only. With Open contour, edges
clicked one after another make one contour: each must join an end of the last (a click that does
not is refused, with the reason in the status bar), a click on an end takes it off again, and
Enter or **Finish** makes it one item of the list (Done finishes it too; Esc drops it). An edge
that closes the chain finishes it as a closed contour. The edges being picked are drawn in the
geometry's colour. A click on an edge already in the list takes its whole item out, in every
mode. The list shows each numbered contour as one row, "Open contour n" with **Flip** and
**Reverse**; on a machining boundary an open one is shown in red with the reason.
"Extend to tangent edges" is left for later.

**Project file version 3.** A geometry entry may carry `"contour": n` (n ≥ 1), `"reverse": true`
and the sides `"left"` and `"right"`. Version 2 files open unchanged: their edges have no
contour number and make closed loops with the others, as they did; a version 2 build refuses a
version 3 file rather than lose the numbers.

## Update (#117): fewer pick modes, extended ends, the side in the view

Trying the above showed **Closed contour** and **Single edge** taking the same thing from a click,
and **Flip** and **Reverse** unclear. The pick bar is now **Contour** (an edge's whole outline or a
face's; Shift-click takes one edge as an open contour of its own), **Open contour** (one edge and
Enter or a double-click is an open contour of that edge) and **Face**. Face then went too: a
click on a face in Contour mode already takes it (its outline and its holes, as one row), so
the bar is **Contour mode** with **Closed** and **Open**, and a machining boundary, which takes
no open contours, has no bar. A click in Closed mode on
an edge that is on no flat face across the tool axis has no closed outline to take: it becomes an
open contour of its own, with a note in the status bar, rather than an edge that closes nothing.
The tool axis it looks along is the operation's (a test checks a turned-over operation, Tilt
180°, takes the bottom face's loop).

Each list row is the contour's name and a settings button (a double-click on the row opens it
too): the dock is too narrow for the fields. The settings show **Reverse side** and an open
contour's extensions, applied together on OK. Unticked, a contour runs on the side it opens to
(away from the part), still stored as no side of its own, so older files keep theirs; ticked,
the other side (Inside, or the other of Left and Right) is stored. The 3D view
draws, while the operation is selected, the final pass's tool path beside each contour (as the
strategy computes it: `contourPreview`, `openContourPreview`), the cutter at its start and an
arrow the way it goes. With the side shown, where a contour starts follows from the side and the
climb or conventional setting; the Reverse checkbox is gone, and `reverse` is kept only for files
that set it (shown as **Other end** until cleared).

An open contour has **Extend start** and **Extend end** (`extend_start`, `extend_end` in the
geometry entry, mm, 0 when absent): the path runs on along its tangent at the end the tool starts
from and the one it stops at, before the offset and the leads. A chamfer's simulation zone takes
the extended path too.

A contour or chamfer whose top is at or below its floor (an edge at the part's extreme along the
tool axis, measured from Top of part) cuts one level at the floor instead of nothing.

## Rejected

- **A list of contours in the operation instead of numbers on the edges.** Cleaner, but every
  reader of `Operation::geometry` (picking, holes, heights, the queries, the agents' commands)
  would change. The number keeps one list and old files as they are.
- **Inferring open runs from the edges.** Two runs that happen to touch would merge, and an edge
  picked alone next to a loop would join it: the user's grouping is the only reliable one.
- **Open contours as machining boundaries, closed by a straight line.** That would cut an area
  the user did not draw; refusing says what is wrong where it is set.
