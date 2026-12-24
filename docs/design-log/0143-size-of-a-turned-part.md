# DL-0143: The size of a part turned in its stock

- **Status:** implemented
- **Module:** libs/cad (`Model::bounds`), libs/document (`Document::modelBounds`,
  `WorkedOutStock`)
- **Patent gate:** low (citation only). Bounding boxes of a B-rep.
- **Author(s):** OxCAM contributors

## Problem

Stock sized from the part, fixed stock placed on it, WCS origins on the part's or the stock's box
and the part variables of formulas all ask `Document::modelBounds` for the part's box along some
axes. It turned the eight corners of the box the part has along its own axes and took the bounds
of those. That is exact while the axes line up; for a part drawn at an angle to its origin the
box is mostly empty, and the corners of an empty box are where no part is. A 90 × 26 mm plate at
32° measured 100 × 93 mm along its own long edge
([issue #554](https://github.com/just-push-it/OxCAM/issues/554)).

## Approach

**Measured on the part.** `cad::Model::bounds(axes)` gives the box of the shape itself along any
orthonormal axes:

1. A copy of the shape is meshed once per model (0.01 mm chord deflection). The mesh's points lie
   on the faces, so the part reaches at least that far.
2. Only the faces whose points come within ten times the deflection of the furthest on any side can
   set the size. The others are skipped, which keeps a large model quick.
3. Each of those is measured by its edges (`BRepBndLib::AddOptimal`), which is all a flat face, a
   cylinder, a cone or an extrusion needs. On any other surface the furthest point can be inside the
   face: a sphere's is its centre plus the radius, and on the rest a climb from the mesh's highest
   points (Levenberg's method on the surface's derivatives) ends where the surface is level along
   the axis, and counts when that is inside the face's edges.
4. The result is held against the face's points. Short of them, more than three times the deflection
   past them, or with a climb that got nowhere, the side is taken 0.01 mm past the points, so the box is
   never short of the part.

`AddOptimal` on whole faces was tried first. On a trimmed freeform face it takes high spots of
the surface outside the edges (5 mm on `bumpy_cap.step`), and it can miss one inside them.

**Where the axes line up, nothing is computed differently.** `Document::modelBounds` still takes
the corners of the model's own box, and only replaces the sides along axes that are none of the
model's (off by more than 1e-6). A part turned about Z only keeps its Z to the last bit, and one
placed along its stock, quarter turns included, keeps all of it.

**Turn about**, on a model's page, still turns about the middle of the model's own box: the middle of
the measured one moves as the part turns, and turning there and back would not return the part.

**Kept.** The result is kept in the model by the axes in its own frame, so moving the part measures
nothing again, and shared with the document's snapshots. Any thread may ask; a second one asking
for the same axes waits for the first.

**The worked-out stock is stored.** `Setup::workedOut` holds what the stock settings came to: its
shape, size and place (`worked_out_stock` in the file, project version 12). Everything that needs
the stock reads that, through `Document::stockShape`: the views, the setup page, toolpaths, the
simulation, the workholding, queries and setup sheets. Turning stock sized from the part, which is
the part's outline about the spindle and its offsets, has never used the box and still does not. A
prepared dovetail (`StockShape::prepared`) is not stored: it follows the workholding.

`Document::modify` works it out again (`keepWorkedOutStocks`) when the edit changes what it is
worked out from: the stock settings, the stock axes, which part or stock model it is, that model's
file or placement, or whether the machine is a lathe. A formula that sets one of these counts as the
edit. The WCS origin on the stock's or the part's box is measured again in the same step, so one Undo
takes both back. A setup whose stock comes from an earlier setup has no shape of its own and follows
that one. Any other edit leaves the stock and the origin to the last bit. The commands and the Python
module edit through `modify`, so they do the same; `setup.set` refuses the stored stock itself.

**Projects from before.** A file of version 11 or earlier gets, on opening, the stock the old
measurement gives, so it opens as it was left and is not marked as changed. For a turned part the old
boxes of the part and of a stock model are stored as well (`earlier_boxes`): formulas are evaluated on
every edit, and with `#part_size_x` from the corrected measurement an edit to a tool would have moved
the stock. An origin on the part's box is measured on them too. They go when the stock is worked out
again. The old measurement (`Document::modelBoxBounds`) is used for nothing else but fixtures (below).

The cache keys leave the stored stock out, except for a turned part whose stock has been worked out
since: the same settings gave that project another stock before. The keys also go on
saying the format versions they had: project 9, tool library 7, machine 20, fitting 3 and workholding 5
(`keyText`), so a new version of a format changes no key by itself. What it adds is written only where
it is used. So a project from before keeps the keys of its saved toolpaths, and `kToolpathRevision` stays.

**A stored stock that does not match its inputs.** The stored one is used. A file whose stock settings
were changed by hand or by a script outside OxCAM opens with the stock it holds, until an edit of a
stock setting; a script that leaves out `worked_out_stock` gets it worked out on opening. Comparing the
two on opening would bring back what this avoids: a stock that changes because the program does.
Formulas are evaluated on opening, as before. One that then gives a stock setting another value than the
file has is an edit of that setting, and the stock and the origin are worked out from it.

**On a lathe** the default WCS origin is the middle of the part's box, and that is the spindle axis.
Where the part is only turned about the spindle, the middle is that of the part's own box
(`middleTurnedAboutSpindle`), as it was, so turning the part does not change the line it is turned
about; bar stock is centred on the same line. Where the part is tilted to the spindle, it is the middle
of the part's corrected box: for a round part drawn at an angle, its axis.

## Sources

- K. Levenberg, "A method for the solution of certain non-linear problems in least squares",
  *Quarterly of Applied Mathematics* 2(2), 1944.
- OpenCASCADE Technology documentation, `BRepBndLib::AddOptimal` (precise bounding boxes of
  shapes).

## Deviations from sources

The check against the mesh and the choice of faces and starting points are our own.

## Correctness and tests

- `tests/unit/cad/BoundsTest.cpp`: the angled plate's exact size along its edge and at other angles;
  twelve fixture parts along 40 random axes each, with no point of a 0.002 mm mesh outside and the
  box no more than that larger; round parts centred on their axis at any turn; the same results from
  several threads. `[boundsbench]` prints the times on a model of 200 parts.
- `tests/unit/document/TurnedStockTest.cpp`: box, round, hex and fixed stock on the angled plate;
  origins on its box; parts placed and turned at random, never outside their stock; the bounds along the
  16 square placements by 16 square axes equal to the old ones bit for bit. Projects saved by versions 9
  and 11 (`tests/fixtures/project-v9` and `project-v11`) open with their stock and origin to the last bit,
  keep them through edits of other things and through saving, and get the right ones from each kind of
  stock edit, undone in one step. Stored stock in hand-edited files; the keys after a stock setting is
  changed and set back; the spindle axis of a part turned on a lathe.
- `tests/unit/document/ParallelsTest.cpp`: a vise's parallels (DL-0144) leave the stored stock and the
  origin alone and move the work on the machine.

## Known limitations

- The box of the fixtures (an origin or a placement on it) is still that of the corners of their own
  boxes, too large for a fixture turned from the axes. A placement on the machine is measured when it is
  used, so correcting it would move the work in saved projects.
- The setup page's **Beyond part** figures measure the part itself, so in a project from before they show
  how far its larger stock reaches past the part.
