# DL-0113: Stock prepared for a dovetail holding

- **Status:** implemented: the holding's tenon and locating slots, the prepared blank as a
  solid, the blank as a setup's stock, and the blank as a model (steps 1 to 4 below).
- **Module:** libs/document (`StockHolding::slotOffsets`, `slotWidth`, `slotDepth`;
  `dovetailTenon`, `dovetailBlank`, `checkDovetailBlank` in `Workholding.hpp`; `Stock::prepared`;
  `PreparedStock`, `StockShape::prepared` in `Stock.hpp`; `stockMeshInWcs`; `DovetailTenon`,
  `DovetailBlankSpec`, `ModelEntry::blank` in `Project.hpp`; `Document::addDovetailBlank`,
  `setDovetailBlank`; `resizedSubShapes` in `ResizedModel.hpp`; `dovetailCutterWarnings` in
  `Generate.hpp`; the commands `model.add_dovetail_blank`, `model.set_dovetail_blank`),
  libs/view (`Scene::setStock`), apps/opencam-gui (the workholding editor's holdings table, the
  setup page's stock section, the model page)
- **Patent gate:** low (citation only). A trapezoid swept along a line and boxes cut from it,
  and corners matched by their order along the axes; nothing here plans a toolpath.
- **Author(s):** OxCAM contributors

## Problem

A dovetail fixture holds stock by a tenon machined on the stock's bottom, and locates it along
the dovetail by a pin or key in a slot across that tenon. So every blank is prepared first, in a
vise: the tenon and the slot are cut, then the blank goes to the fixture for the real job.

With a parametric CAD model of the blank this is one saved job: change the stock's size,
regenerate, post. OxCAM has no parametric geometry. It has what the fixture needs, though: a
dovetail holding (DL-0035) already carries the flanks, the seat, the tenon's width and its
depth. Nothing used them beyond closing the flanks and placing the fixture; the stock of a
dovetail setup was a plain box, and DL-0035 lists "the tenon is not checked" as a limitation.

Two things were missing: the rest of what the fixture requires of the stock (the flank angles,
the locating slots), and the prepared blank as geometry.

## Approach

The fixture says what it holds; the prepared blank is generated from that and the stock's size.
One generated solid then serves two jobs: it is the *part* of the preparation job (ordinary
operations are picked on it), and the *stock* of the real job.

This is preferred to a general stock template system (more to build, and it would repeat what
the holding already knows) and to a dedicated "dovetail prep" strategy (it would hide the passes,
entries and feeds in one operation; with a generated part every pass stays an operation the user
sees and edits, ADR-0004).

The work is in four steps.

### 1. What the holding requires (implemented)

- **Dovetail angles.** Not typed: read from the flanks. With `up` the template's up and `aT` the
  holding's X (from flank A to flank B, square to up), a flank datum with outward normal `n` has
  the angle `atan2(|aT·n|, −up·n)` between the seat's plane and the flank: 60° for a 60°
  dovetail, the figure a dovetail cutter is named by (DL-0111), 90° for a straight side. A
  member moves its flank along a line, so the angle is the same at every opening. A flank whose
  normal points up (`up·n > 0`) leans away from the tenon and would not hold the stock down: it
  is refused, naming the flank. The two flanks may have different angles. The editor shows the
  angles in the holdings table.
- **Locating slots.** `slotWidth` (along the dovetail), `slotDepth` (up from the tenon's
  bottom) and `slotOffsets`: one position per pin, each slot's middle from the stock's middle
  along the dovetail (the holding's Y, `up × aT`). A fixture block carrying several dovetail
  vises has one pin each, so the positions are a list; the slots are all of one size. No
  positions: the fixture locates no slot. Validation refuses positions without a width and a
  depth, and slots that overlap.
- `dovetailTenon(template, holding, width)` gathers this as a `DovetailTenon`: the width a setup
  types, else the holding's tenon width, else between the flanks as modelled (the same order
  `poseWorkholding` uses); the depth; the two angles; the slots.

In the file the slot is `slot_width`, `slot_depth` and `slot_offsets` on a dovetail holding,
written only when the holding has one, so fixtures without slots are written exactly as before
and the toolpath keys of existing projects do not change. The format stays version 4: a build
from before this entry refuses a file with a slot (unknown property) rather than reading it as a
fixture without one.

### 2. The prepared blank (implemented)

`dovetailBlank(tenon, size)` builds the solid in the holding's coordinates: X from flank A to
flank B, Y along the dovetail, Z up, the origin at the middle of the tenon's bottom. That is the
point a dovetail holding places (the stock's bottom middle sits the tenon's depth below the
seat, midway between the flanks), so step 3 puts the blank in a setup with the transform the
pose already has. `size` is the stock's box: across, along, and its height with the tenon.

- The section across the dovetail is one polygon: the tenon's bottom from
  `−w/2 − d·cot(αA)` to `w/2 + d·cot(αB)`, its flanks up to the shoulder at height `d` (width
  `w`), the shoulders out to the stock's sides at `±size.x/2`, and the body up to `size.z`. It is
  swept along Y over the stock's length (`cad::prismSolid`). The tenon is centred across the
  stock, as the holding centres it.
- Each slot is a box cut from it (`cad::subtracted`): across the whole stock, `slotWidth` along
  Y about its position, from below the bottom up to `slotDepth`. A slot deeper than the tenon
  runs through the shoulders too.
- Refused, naming the values: a tenon wider at its bottom than the stock, stock no taller than
  the tenon's depth, a slot that does not fit in the stock's length, slots that overlap, a slot
  as deep as the stock is tall.

The solid is an exact B-rep (planar faces only), so faces and edges can be picked on it and it
can be written as STEP like any model.

### 3. The blank as a setup's stock (implemented)

Not a stock shape of its own: a property of box stock, `Stock::prepared` ("Prepared for the
dovetail" on the setup page, offered when the setup's holding is a dovetail). The box stays what
it was, fixed or sized from the part: the block before the tenon was cut, its height with the
tenon. So everything that works on the stock's extent is untouched (the WCS origin on the stock's
box, heights from the stock's top and bottom, the stock's outline, the placement on the machine,
and the workholding's pose, which already puts the box's bottom middle the tenon's depth below
the seat).

`resolveStock` adds to the box what is cut from it, as `StockShape::prepared` (a
`PreparedStock`): the tenon from `dovetailTenon` with the setup's typed tenon width, and where
the blank of step 2 sits, taken from the same quantities the pose uses, so the two cannot
disagree:

- With `H = holdingFrame(up)` (the holding frame in the stock's axes) and `a` the stock's X
  turned by the setup's rotation (0, 90, 180 or 270 degrees about Z), the blank's axes in the
  stock's are `H·a`, `H·(Z × a)` and `H·Z`. Each lies along a box axis, so the blank's size is
  the box's size along them.
- Its origin is the box's middle moved half its height against `H·Z`: the bottom middle.
- The setup's shift moves the stock along the dovetail over the pins, which stay on the fixture:
  each slot is at `offset − shift` in the stock.

What uses the solid: the simulation's first stock and the stock before an operation for rest
machining (`stockMeshInWcs` meshes `dovetailBlank`), and the 3D view. The pose takes the box
(`stockMeshInWcs(…, false)`): the same bounds, no solid to build each time it is asked.

When the blank cannot be made (no workholding, a holding that is no dovetail, a flank leaning
away, and what step 2 refuses, checked by `checkDovetailBlank` without building the solid), the
reason is kept in `PreparedStock::problem` and the box still resolves. The setup page shows the
reason in place of the tenon; the fixture still shows where it holds; the view shows the box; the
simulation refuses with the reason. Nothing falls back to simulating the plain box.

In the project file the stock has `prepared: true`, written only when set (project format 3
unchanged; an earlier build refuses the unknown key). The toolpath and simulation keys already
take the setup and its workholding template, so a changed slot or shift is a changed key.
Existing projects have no prepared stock and cut as before: `kToolpathRevision` is not bumped.

### 4. The blank as a model (implemented)

A project model made from values instead of read from a file: `ModelEntry::blank`, a
`DovetailBlankSpec` (the tenon of step 1 and the stock's size). It is the part of the
preparation job. Changing a value makes the model again, and what was picked on it follows.

**A model like any other.** The blank of step 2 is written as STEP and kept as the model's file
(`models/<sha256>.step`), and the B-rep the project works on is that file read back. So the
model is drawn, picked, placed, used as a setup's part and saved by the code every model goes
through, its faces are numbered the same now and when the project is opened again, and its
revision in geometry ids (the file's hash) changes when it is made again, as for a replaced file.
The values are kept with the model in the project file (`dovetail_blank`, written only for such
a model: format 3, which a build from before this entry refuses for the unknown key). A model
whose file is replaced (`model.replace`) is an imported model from then on.

**Where the values come from.** `model.add_dovetail_blank` takes them as arguments, or from a
setup whose stock is prepared (step 3): the tenon with the setup's typed width and the slots
where its shift puts them, the stock's size, and the placement that puts the model where the
stock is. The setup page has **Add as a Model** for that. The values are then the model's own:
the model page shows them and `model.set_dovetail_blank` changes them. They are copied, not
linked: the preparation job is usually another project than the job on the fixture, in a vise,
and a saved preparation project must open without the fixture.

**Picks across a change of size.** A reference is an index and a geometric signature (DL-0005).
A blank of another size has every centroid and area changed, so no signature matches. What does
not change is the shape: the same faces, edges and corners, moved. `resizedSubShapes(before,
after)` finds them:

1. Along each axis, the corners' coordinates are ranked (equal ones, within 1e-6 mm, share a
   rank). Both solids must have the same number of ranks along each axis.
2. A corner of `before` is the corner of `after` with the same three ranks. No two corners may
   share their ranks, and every corner must be found.
3. An edge is the edge between the same two corners (its ends are its middle moved half its
   length each way along its direction; all edges must be lines).
4. A face is the face with the same edges.

If any step is not one to one, there is no match. The blank's corners keep their order along
each axis whatever its values: across the dovetail the stock's side, the tenon's bottom corner,
the flank at the slots' depth and the shoulder's corner follow each other on each side; along it
the ends and each slot's two walls; upwards the bottom, the slots' floor, the shoulder and the
top. So a blank with the same number of slots matches, however its sizes, angles and slot
positions change. It does not match when the shape changes: a slot more or fewer, a flank made
straight (its bottom corner meets the shoulder's), slots as deep as the tenon or deeper where
they were shallower, a tenon as wide as the stock.

`Document::setDovetailBlank` then, as one undo step: with a match, each reference on the model
is found on the old blank by its signature, moved to the matching index and given the signature
it has on the new blank; without one, references are matched by signature as `replaceModel`
does, so what did not move is kept and the rest is reported as broken (the model page says how
many; the operations show them). Values that make no blank are refused and nothing changes.

The index alone (the first idea in this entry's proposal) was not used: the solid comes from
boolean cuts, and nothing promises their faces the same order for other sizes. Names for the
generated faces were not needed either.

**The cutter's angle.** `dovetailCutterWarnings`: an operation whose tool is a dovetail cutter
(DL-0111), on a generated blank (the models its geometry is picked on, else the setup's part),
gets a warning with its toolpath when the angle the cutter is named by (90 degrees less its
edge's lean) is neither flank's angle within 0.01 degrees. It is a warning only: the toolpath is
what it would be without it.

Toolpaths are keyed by their model's file, so a blank made again has its operations generated
again; nothing cuts differently in a project without such a model, and `kToolpathRevision` is
not bumped.

## Sources

- Plane trigonometry of a trapezoid; no published algorithm is used. The matching of a resized
  solid's corners by their ranks along the axes is this project's own, for flat-faced solids
  generated from a few lengths.
- DL-0035 (workholding templates: the dovetail holding and how it is placed), DL-0111 (the
  dovetail angle as a cutter is named by it), DL-0005 (persistent references), DL-0096 (stock
  from a model).

## Deviations from sources

None.

## Correctness and tests

`tests/unit/document/WorkholdingTest.cpp`, `[dovetail]`:

- The test dovetail fixture's flanks (30° from vertical) give 60° on both sides; the width is the
  modelled one, then the holding's, then a typed one; the bottom width follows.
- A holding without slots is written without the slot keys; one with slots round-trips;
  positions without a size and overlapping slots are reported.
- A flank leaning away from the tenon and a holding that is no dovetail are refused.
- The blank: one solid of 10 planar faces with the volume of the body plus the tenon's
  trapezoid, the bounds of the stock's box about the bottom middle, flank faces with the normals
  the angles give, and points just inside and outside the tenon at its bottom and shoulder.
  Flanks of different angles (one straight). Two slots take the tenon's section up to their
  depth each; a slot deeper than the tenon also takes the body across the whole stock.
- Every refusal above, by its message.
- A setup's prepared stock: the blank's size, origin and axes; in the fixture's coordinates its
  origin is the tenon's depth below the seat between the flanks and its axes are the holding's;
  the mesh has the box's bounds, a shoulder at the tenon's depth and nothing at the bottom beyond
  the tenon. Turned 90 degrees with a typed tenon width and a shift: the size's axes swap, the
  slots move by the shift, and a slot is at the same place on the fixture with and without the
  shift. Without a workholding, with a vise, and with a tenon wider than the stock: the box
  resolves with the reason, there is no mesh, the workholding still poses. The file has
  `prepared` only when set.
- A blank as a model: its volume is the blank's; its values are in the file with it and read
  back, the slot keys only with slots.
- `resizedSubShapes` between the model and a blank of another size, tenon, flank angle, slot
  size and slot positions: every face, edge and corner maps one to one; the top maps to the top
  at the new height, a slot's floor to the same slot's floor where it is now; only the flank
  whose angle changed has another normal. No match with a slot fewer, with a flank made
  straight, or with no model.
- An operation with two faces, an edge and a corner picked on the blank, the blank resized:
  nothing is broken, each pick has the signature of what it is on now, the edge is still an edge
  of the floor it was on; the same values again are no undo step; undo and redo give the blank
  and its picks back. With a slot fewer: the top is still found, the removed slot's floor is
  reported broken. A tenon wider than the stock and an unknown model are refused, nothing
  changed.
- A 60 degree dovetail cutter on the blank: no warning with 60 degree flanks, none while one
  flank is 60 degrees, one naming both angles with both at 45; none for an end mill.
- The commands: a blank from values (flank B as flank A when not given, its bounds), resized
  (a new revision, the values not given kept, one undo step), refused without a required value
  and for values that make no blank; from a setup's prepared stock (refused before the stock is
  prepared): the stock's tenon and size, and bounds equal to the stock's box in the project.

## Known limitations

- **The blank's values are copied from the fixture, not linked.** A fixture whose holding is
  edited afterwards does not change blanks already made from it.
- **A change of shape breaks picks on what changed.** Another number of slots, a flank made
  straight or a slot depth crossing the tenon's depth gives the blank other faces: references
  are then matched by signature, which finds only what did not move.
- **The cutter's angle is checked on generated blanks only**, and by a warning: no operation
  lays its toolpath out for a dovetail cutter's undercut yet (DL-0111).
- **Not checked in the running application.** The model page's values and the setup page's
  button are covered by the commands' tests, not by a GUI check.
- **Toolpaths that work from the stock's outline see the box.** Only the simulation and rest
  machining (the stock before an operation) take the prepared solid.
- **The stock is not checked against the fixture's bodies.** The tenon fits the flanks because it
  is made from them; the slots are where the holding says the pins are, not where its model has
  them.
- **Box stock on a mill.** Stock from a model and bars are not prepared; a lathe's workholding
  stands on its spindle axis whatever the setup says, which this does not follow.
- **Fixed stock of earlier files kept in the project frame** (`box_min`, `box_max`) is not
  prepared until the setup page edits it (which sizes it where it is).
- **Slots only, all of one size.** A round pin sits in a slot of its diameter; a blind hole for
  a pin, and slots of different sizes on one fixture, are not described.
- **Slot positions are from the stock's middle**, not picked on the fixture's pins: the user
  types where the pins are from the middle of the dovetail's length.
- **The tenon is centred across the stock**, and runs its whole length.
- **A flank turned about the vertical** (not parallel to the dovetail) is measured in the plane
  across the dovetail only.
