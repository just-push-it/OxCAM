# DL-0113: Stock prepared for a dovetail holding

- **Status:** implemented: the holding's tenon and locating slots, the prepared blank as a
  solid, the blank as a setup's stock, and the blank as a model (steps 1 to 4 below).
- **Module:** libs/document (`StockHolding::floorDepth`, `floorClearance`, `tenonDepth()`,
  `slotOffsets`, `slotAcross`, `slotWidth`; `dovetailFloorDepth`, `dovetailTenon`, `dovetailBlank`, `checkDovetailBlank` in `Workholding.hpp`; `Stock::prepared`;
  `PreparedStock`, `StockShape::prepared` in `Stock.hpp`; `stockMeshInWcs`; `DovetailTenon`,
  `DovetailBlankSpec`, `ModelEntry::blank` in `Project.hpp`; `Document::addDovetailBlank`,
  `setDovetailBlank`; `resizedSubShapes` in `ResizedModel.hpp`; `dovetailCutterWarnings` in
  `Generate.hpp`; the commands `model.add_dovetail_blank`, `model.set_dovetail_blank`),
  libs/cad (`slotSolid`, `subShapeExtent`, `edgeVertices`), libs/view (`Scene::setStock`), apps/opencam-gui (the workholding wizard and the editor's holdings table,
  the setup page's stock section, the model page)
- **Patent gate:** low (citation only). A trapezoid swept along a line and round-ended slots cut from it,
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
  holding's X (square to flank A's plane and to up, towards flank B; not the line between the
  flanks' middles, which leans along the dovetail when one flank is shorter than the other), a
  flank datum with outward normal `n` has
  the angle `atan2(|aT·n|, −up·n)` between the seat's plane and the flank: 60° for a 60°
  dovetail, the figure a dovetail cutter is named by (DL-0111), 90° for a straight side. A
  member moves its flank along a line, so the angle is the same at every opening. A flank whose
  normal points up (`up·n > 0`) leans away from the tenon and would not hold the stock down: it
  is refused, naming the flank. The two flanks may have different angles. The editor shows the
  angles on the dovetail's page and in the holdings table.
- **The tenon's depth, clear of the floor.** The stock sits on the seat by its shoulders and
  must not reach the fixture's floor between the flanks. The floor is not picked: it is where
  the flanks end. `dovetailFloorDepth` measures each flank's face along up
  (`cad::subShapeExtent`: its corners, and points along its curved edges; flat faces only, a
  face's boundary does not hold the extremes of a curved one) and takes the seat's height less
  the lowest point of the flank that ends higher. That is kept on the holding as `floorDepth`,
  so resolving a setup's stock needs no B-rep. A floor that cannot be measured (a flank's model
  not loaded, a flank that is no picked flat face) is told apart from flanks that end at the
  seat: the editor keeps the floor it read before only for the first. With no depth typed
  (`depth` 0, the default), the tenon is `floorDepth − floorClearance` deep
  (`StockHolding::tenonDepth()`), the clearance 0.5 mm unless the user sets another. A typed
  depth is used as typed. Stock is not prepared with a typed depth that leaves less than the
  clearance above a known floor (`dovetailTenon` refuses, with the numbers; the wizard refuses
  it too), but the fixture stays valid: one made before the floor was read, with its typed
  depth, still holds plain stock. Refused as a fixture, naming the holding: no typed depth and
  no floor read, and a clearance as large as the floor is deep.
- **The clamp is as modelled.** A dovetail vise is usually modelled with its clamping side at
  the position the stock is made for, so the wizard does not ask for a moving part: it asks for
  the two flanks and the seat, and the tenon's width is the flanks' as modelled unless typed. A
  member can still be given to a flank in the editor (DL-0035).
- **Locating slots.** The pins are taken as round. Each has a position along the dovetail
  (`slotOffsets`, from the stock's middle, the holding's Y, `up × aT`) and across it
  (`slotAcross`, from the tenon's middle towards flank B; empty = all on the middle line). The
  slot is a half circle of `slotWidth` about the pin with straight walls from it out through the
  side of the stock the pin is nearer (flank B's side when it is on the middle), as deep as the
  tenon: from its bottom up to the shoulder. The depth is not a value of its own (it was, as
  `slotDepth`; nothing needs a slot shallower than the tenon, and one deeper cut into the
  stock above the shoulder and gave the blank other faces whenever the two depths crossed). So
  it is open at one end, for an end mill to run in from the side and
  back out, and closed at the other: it does not cross the stock. A fixture block carrying
  several dovetail vises has one pin each, so the positions are lists; the slots are all of one
  size. No positions: the fixture locates no slot. Validation refuses positions without a width,
  positions across that are not one per slot, and slots that overlap
  (`overlappingDovetailSlots`): two nearer than a width along the dovetail that open to the same
  side, or that open to opposite sides with their pins nearer than a width (a slot is all that
  is within half a width of the line from its pin out through its side). Two at the same place
  along it that open to opposite sides and stay apart are two slots.
- **Pins picked in the wizard.** The wizard asks for the locating pins after the seat (optional,
  any number: a click on a pin's round side adds it, a second click takes it out).
  `dovetailPins(template, holding, picks, modelOf)` reads each: the face must be a cylinder whose
  axis stands along up (anything else is refused, naming what a pin is picked by). A pin's
  position along the dovetail is its axis's from flank A's point, along `up × aT`; across it,
  from the middle between the flanks at the seat (`flankAt` of A and B), along `aT`, so its sign
  says which side the slot opens through. The diameter is the largest pin's, and `top` is how
  far the highest pin's top is below the seat: of the whole pin, that is every round face of
  the part on the picked face's axis, so a stepped pin picked by its lower step is as tall as
  it is. Two picks of one pin (its two half faces) are one
  pin. `setDovetailSlots(holding, pins, width)` writes them to the holding: the slot is as wide
  as the pin unless a width is typed. A typed width less than the pin's diameter is refused
  with the numbers (the holding keeps the slots, not the pins, so nothing later could tell),
  and so is a pin that stands above the seat: a slot ends at the shoulder, so the stock would
  not sit over it. A pin whose top is not above the tenon's bottom is refused too: a slot
  starts there, so the pin would locate nothing (each pin: `lowest` is the lowest pin's top). The wizard's last
  page shows the width with what was read, and the tenon and slots the stock is cut to. The
  picks are not kept in the template: the positions and sizes are, as if typed.
- `dovetailTenon(template, holding, width, travel)` gathers this as a `DovetailTenon`: the width
  a setup types, else the holding's tenon width, else between the flanks with the members where
  the setup has them (the same order and the same opening `poseWorkholding` uses); the depth
  above; the two angles; the slots. A pin's position across is kept from the middle between
  the flanks as modelled, and the stock is centred between the flanks as the width closes
  them: where only one flank moves, the tenon's slots are moved across by how far that middle
  moved (`centre(travel for the width) − centre(as modelled)`), so they stay at the pins.

In the file a dovetail holding has `slot_width`, `slot_offsets` and `slot_across`
(the last only when a pin is off the middle; a `slot_depth` of a file from when slots had one
is read past, in a holding and in a generated blank, and not written), `floor_depth` when a floor was read and
`floor_clearance` when it is not 0.5, each written only when it says something, so fixtures
without slots or a floor are written exactly as before and the toolpath keys of existing
projects do not change. A file from before the floor was read has a typed depth and is used as
it was. The format stays version 4: a build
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
- Each slot is a solid cut from it (`cad::subtracted`), made by `cad::slotSolid`: the profile
  is a half circle of diameter `slotWidth` about the pin at (across, along) and two lines from
  its ends past the stock's nearer side, swept from below the bottom up to the shoulder.
- Refused, naming the values: a tenon wider at its bottom than the stock, stock no taller than
  the tenon's depth, a slot that does not fit in the stock's length, a pin so far across that
  its half circle does not fit in the stock's width, a slot whose round end is not inside the
  tenon where it cuts it (it would cut the tenon through: measured at the
  shoulder, where the tenon is narrowest), slots that overlap.

The solid is an exact B-rep (planes, and a half cylinder at each slot's end), so faces and edges
can be picked on it and it can be written as STEP like any model.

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
  each slot is at `offset − shift` along the stock, and where it was across.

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
A later setup that takes its stock from the prepared one is keyed by that setup's workholding
template too, whether or not it has a workholding itself.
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
3. An edge is the edge between the same two corners (`cad::edgeVertices`; an edge may be
   curved, as a slot's round end is). No two edges may join the same two corners.
4. A face is the face with the same edges.

If any step is not one to one, there is no match with these ranks. Ranks over the whole solid
are tried first. They fail when two corners that do not belong together pass each other along
an axis: a slot's end across the dovetail against the tenon's corners, when the pin or a flank's
angle moves. So the match is tried again with the ranks along one axis (X, then Y, then Z) taken
within each line of corners that share their ranks along the other two; the first that is one to
one is used.

So a blank with the same number of slots, each still opening to the same side, matches however
its sizes, angles and slot positions change, as long as its corners keep their order in one of
those four ways. It does not match when the shape changes: a slot more or fewer, a slot opening
to the other side, a straight tenon as wide as the stock.

`Document::setDovetailBlank` then, as one undo step: with a match, each reference on the model
is found on the old blank by its signature, moved to the matching index and given the signature
it has on the new blank. Without one, `sharedSubShapes` (Known limitations) says which faces,
edges and corners are still the same: a reference on one of them moves and gets its new
signature in the same way. What that does not find is matched by signature as `replaceModel`
does, which keeps what did not move, and the rest is reported as broken. The face a sketch was
made on is followed the same way (the model page says how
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
- The wizard's pins: a pin on the fixture's floor gives a slot at its place along and across,
  as wide as the pin; a typed width is used instead, and one less than the pin refused; a second
  pin on the other side has the other sign; two picks of one pin are one slot; a flat face is
  refused.
- The floor: the test fixture's flanks end at its base's top, so the floor's depth is the seat's
  height above it (not measured without the parts' models, and for a vise); the tenon is that
  less 0.5 mm and follows another clearance; a typed depth is used, and one that reaches into
  the clearance is refused by `dovetailTenon` while the fixture stays valid; no depth and no
  floor, and a clearance that leaves nothing, are refused; the floor's keys are in the file only when set,
  and a record with a floor and no depth has none typed. Flanks that end at the seat measure 0.
  The pose seats the stock that depth below the seat.
- The width with a member moved as a setup has it; a flank whose middle is elsewhere along the
  dovetail gives the same angles and width.
- A flank leaning away from the tenon and a holding that is no dovetail are refused.
- The blank: one solid of 10 planar faces with the volume of the body plus the tenon's
  trapezoid, the bounds of the stock's box about the bottom middle, flank faces with the normals
  the angles give, and points just inside and outside the tenon at its bottom and shoulder.
  Flanks of different angles (one straight). Slots: each takes a half circle about its pin and
  the strip from it to the nearer side, by volume (computed from the section); a point beyond
  the pin on the far side is still stock; a pin on the middle opens to flank B's side; a pin
  too far across, a slot wider than the tenon where it cuts it, and positions across that are
  not one per slot, are refused. Two slots at one place along the dovetail: accepted opening to
  opposite sides and apart, refused when their ends meet or they open to the same side.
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
  back: the slots' positions only with slots, their width also without (it is there when a
  slot is added again).
- `resizedSubShapes` between the model and a blank of another size, tenon, flank angle, slot
  size and slot positions: every face, edge and corner maps one to one; the top maps to the top
  at the new height, a slot's floor to the same slot's floor where it is now; only the flank
  whose angle changed has another normal, and the slots' round ends map to round ends. A flank
  made straight still matches. No match with a slot fewer, with a straight tenon as wide as the
  stock, or with no model.
- An operation with two faces, an edge and a corner picked on the blank, the blank resized:
  nothing is broken, each pick has the signature of what it is on now, the edge is still an edge
  of the floor it was on, a sketch made on the top is on the top where it is now; the same values again are no undo step; undo and redo give the blank
  and its picks back. With a slot fewer: the top is still found, the removed slot's floor is
  reported broken. A tenon wider than the stock and an unknown model are refused, nothing
  changed.
- A 60 degree dovetail cutter on the blank: no warning with 60 degree flanks, none while one
  flank is 60 degrees, one naming both angles with both at 45; none for an end mill.
- The commands: a blank from values (flank B as flank A when not given, its bounds), resized
  (a new revision, the values not given kept, one undo step), refused without a required value
  and for values that make no blank; from a setup's prepared stock (refused before the stock is
  prepared): the stock's tenon and size, and bounds equal to the stock's box in the project.
- `gui.workholding_wizard_dovetail` (`oxcam-gui-test --wizard-dovetail-test`, on
  `dovetail_pins_assembly.step`: the test fixture with a pin 6 mm across and 4 mm high on its
  floor, 10 mm towards flank B): a wrong face clicked for the first flank and taken back with
  Clear is asked again; a flat face is refused as a pin; the pin clicked, clicked again (taken
  out) and clicked again; the last page says what the stock is cut to; the finished template
  has one slot where the pin is, 6 mm wide, under a 5.5 mm tenon.

## Known limitations

- **The blank's values are copied from the fixture, not linked.** A fixture whose holding is
  edited afterwards does not change blanks already made from it.
- **A change of shape breaks picks on what changed.** Another number of slots or a slot opening
  to the other side gives the blank other faces.
  `sharedSubShapes(before, after)` then keeps what is still the same: a face is the face of
  the same kind and direction (a plane's outward normal; a cylinder's axis and radius) whose
  middle is nearest, when each is the other's nearest, both are a plane their solid ends at or neither is
  (the bottom is not a slot's floor) and both solids have as many faces in that plane (the shoulders and the slots' tops, all in one plane, are not found when a slot
  is added or taken out); an edge is the one edge between the same two faces and a
  corner the one corner on the same faces, when those are found. What that does not find is
  matched by signature, which finds only what did not move; the rest is reported as broken.
- **The cutter's angle is checked on generated blanks only**, and by a warning: no operation
  lays its toolpath out for a dovetail cutter's undercut yet (DL-0111).
- GUI checks: the setup page's tenon and button and the model page's values
  (`gui.dovetail_blank`, `gui.dovetail_stock_view`), the wizard's dovetail questions
  (`gui.workholding_wizard_dovetail`), the editor's dovetail page with the floor as read and a
  pin picked (`gui.workholding_editor_kind`).
- **The floor is where the flank faces end.** A flank with a relief or a radius at its foot that
  is a separate face ends above the real floor, which gives a shallower tenon (safe); a flank
  face that runs on below the floor (one face down the side of a pocket) gives a deeper one:
  type the depth then. The floor read is kept in the fixture's file and read again when the
  fixture is saved from the editor, not when a part's STEP changes outside it.
- **Toolpaths that work from the stock's outline see the box.** Only the simulation and rest
  machining (the stock before an operation) take the prepared solid.
- **The stock is not checked against the fixture's bodies.** The tenon fits the flanks because it
  is made from them; the slots are where the holding says the pins are: the wizard reads that
  from the model once, and nothing checks it again when a part changes.
- **Box stock on a mill.** Stock from a model and bars are not prepared; a lathe's workholding
  stands on its spindle axis whatever the setup says, which this does not follow.
- **Fixed stock of earlier files kept in the project frame** (`box_min`, `box_max`) is not
  prepared until the setup page edits it (which sizes it where it is).
- **Round pins, slots all of one size**, each opening square to the dovetail through the nearer
  side. A key, a blind hole for a pin, a slot along the dovetail and slots of different sizes on
  one fixture are not described.
- **A floor measured at the seat reads as no floor known.** `floorDepth` 0 is both "not
  measured" and "the flanks end at the seat"; flanks that do not reach below the seat hold no
  tenon, so such a fixture is not a dovetail, and a typed depth is taken as typed there.
- **A pin is read when it is picked**, in the wizard or with the editor's Pick pins (DL-0035):
  its position, and the slots' width while it is not typed. A pin is a cylinder
  standing up: a pin with a chamfer or a dome is picked by its straight side, and its top is the
  end of that side.
- **The tenon is centred across the stock**, and runs its whole length.
- **A flank turned about the vertical** (not parallel to the dovetail) is measured in the plane
  across the dovetail only.
