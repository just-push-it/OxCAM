# DL-0127: A dovetail's fixed flank and centre, and off-centre alerts

- **Status:** implemented
- **Module:** libs/document (`StockHolding::fixedFlank`, `StockHolding::centre`, `dovetailWidth`,
  `dovetailOffCentre`, `onRotaryMount`, `poseWorkholding`, `posedForSetup`, `checkPatternCopies`),
  libs/cad (`ModelInfo::centreOfMass`), apps/opencam-gui (the dovetail wizard, the fixture's
  holding properties)
- **Patent gate:** low (citation only). Plane geometry and a centre of mass.
- **Author(s):** OxCAM contributors

## Problem

A dovetail holding (DL-0035, DL-0113) placed the stock's middle midway between its two flanks as
they closed on the tenon. That is a self-centring dovetail, whose two flanks move together. Most
dovetail fixtures have one flank fixed to the body and a clamp flank that moves: the clamp pushes
the tenon against the fixed flank, so the fixed flank and the tenon's width say where the stock
is, and where the clamp flank is modelled says nothing. A vendor's one-piece model of such a
fixture often has its clamp flank a little open. On a 4th axis (issue #338) that left the stock's
middle 0.283 mm off the A axis: at the seat, the fixed flank was 12.317 mm from the fixture's
mount axis and the clamp flank 12.883 mm. A Rotary circular pattern of 2 × 180° then cut its second
copy 0.566 mm from the feature and gouged its wall. Nothing said so before the simulation.

The holding must therefore know which flank locates, what the fixture is centred on, and say when
the stock ends up off that centre; a pattern about the 4th axis must say when its copies do not
land the part on itself.

## Approach

**Which flank locates.** `StockHolding::fixedFlank` is `None` (self-centring), `FlankA` or
`FlankB` (`"fixed_flank": "a"` or `"b"` in the workholding file, absent for `None`). With `None`
nothing changes: the members close the flanks on the tenon (`travelsForOpening`) and the tenon's
middle is midway between them. With a fixed flank `F`, the tenon's middle across the dovetail is
`flankAt(F) + w / 2` for flank A and `flankAt(F) − w / 2` for flank B (`aT` points from flank A to
flank B), `w` the tenon's width at the shoulder and `flankAt` where the flank's plane crosses the
seat plane. The other flank only has to take the tenon:

- when a member moves the flanks, the member that moves the other flank closes them on `w`,
  within its travel (reach refusals as before). That member is also the one whose range the
  holding's opening range reports and sets (`drivingFace` is flank A when flank B is fixed). The fixed flank must stay where it is: when
  closing moves it (its own member drives the opening, or it follows the other flank's), the
  pose is refused ("the fixed flank '…' of '…' moves … mm when the dovetail closes");
- when no member moves them (a one-piece model), they stay as modelled and the opening between
  them at the seat must be at least `w` (else the reach refusal "the flanks can't hold a … tenon:
  they open …", with the modelled opening as its range). How far the clamp closes onto the tenon
  is not known, so it is not checked.

The locating slots (DL-0113) keep their pins where they are: the tenon's middle moves by the
difference between this middle and the middle as modelled, and the slots across the tenon move the
other way (`dovetailTenon`), for one-piece fixtures too.

**The fixture's centre.** `StockHolding::centre` names a datum (a round face's or circular edge's
axis: a bore, a pin, the mount circle; `"centre"` in the file). Without one, a fixture on a rotary
mount is centred on its mount axis: the line through its mount datum (the template origin without
one) along its up. Its position across the dovetail is the datum's point along `aT`. A picked
centre must be on the fixture's body: one a member carries (or made from a point one carries,
either point of a midpoint) would move as the flanks close and leave the stock off it, so it is
refused ("the centre '…' of '…' moves with '…'").
`onRotaryMount(project, setup)` says whether the setup's workholding stands on a rotary axis: on a
mill, the innermost rotary axis carrying the setup's work (`machine::rotaryLineOf` of the
placement's carrier) is parallel, within 1e-6, to the workholding's up turned onto the machine
(`workMount`'s rotation and the stock frame, DL-0100, DL-0103; where the mount point is does not
matter).

**The tenon width default.** A width typed in the setup, else the holding's, else (`dovetailWidth`)
with a fixed flank and a centre `c` the width whose middle lands on `c`, `2 (c − flankAt(A))` or
`2 (flankAt(B) − c)` (24.634 mm in #338, not the modelled 25.2 mm), else the opening between the
flanks at the seat as before. A centre on the far side of the fixed flank is refused, naming the
flank. Stock prepared for the holding (DL-0113) takes the same width, so the tenon is machined to
what the pose holds.

**Alerts.** Both use a tolerance of 0.01 mm (`kOffCentreTolerance`), the one a chuck's axis on a
rotary axis already had (DL-0100): well below what gouges a wall, well above rounding.

- *A setup:* `poseWorkholding` gives a dovetail's held point (`WorkholdingPose::held`, the middle
  of the tenon's bottom, template coordinates) and, when its middle is more than the tolerance off
  its centre, the warning "the stock's middle is 0.283 mm off the centre of '…'"
  (`WorkholdingPose::offCentre`, one of `warnings`). On a 4th-axis setup (`posedForSetup`) the line
  through the held point along up is measured against the rotary axis that turns the work, as the
  placement puts it on the machine (`offRotaryAxis`, shared with a chuck's check); that warning,
  "the stock's middle is 0.283 mm off the A axis that turns it", takes the place of the one about
  the fixture's centre: on a 4th axis what cuts is the rotary axis. The setup page shows pose
  warnings; the wizard's result and the fixture's result line add the offset from the centre
  (`dovetailOffCentre`).
- *A pattern:* in `checkPatternCopies`, each copy that turns about the WCS X axis (what a Rotary
  circular pattern makes) must take the part's centre of mass to itself: a part a turn about the
  4th axis repeats a feature of lands on itself, so its centre of mass does. Only the copy's turn
  is measured (the linear part of its transform), so a linear pattern around the rotary one, which
  moves the copy as a whole, does not hide it or count as an offset.
  The centre of mass is the B-rep's exact one (`ModelInfo::centreOfMass`, OpenCASCADE's volume
  properties), not a mesh's. More than the tolerance apart is a warning on the operation's
  toolpath: "instance 2 lands the part 0.566 mm from the first". It catches the problem whatever
  holds the part. The toolpath is the same.

**Files.** The workholding format is version 5 (ADR-0002): `fixed_flank` and `centre` on dovetail
holdings, written only when set. Version 4 documents migrate unchanged: self-centring, no centre,
placed as before. A frozen version 4 dovetail is in `tests/fixtures/workholding-v4`. Projects embed
templates as workholding documents, so the project format does not change. The `workholding`
commands take the fields as the file has them.

**Toolpaths.** A fixture keeps its placement until a fixed flank or a centre is set, so no existing
project cuts differently and `kToolpathRevision` is unchanged. Setting either changes the
workholding template a setup's toolpath key includes, so the affected toolpaths are generated
again. (The key has the template as its file has it, version included: toolpaths of setups with a
workholding are generated once when a project saved before is opened, and cut as before.) The
pattern warning is part of a toolpath generated after this change; a cached one gets it
when it is generated again.

## Sources

- OpenCASCADE, `BRepGProp::VolumeProperties` and `GProp_GProps::CentreOfMass` (the volume's centre
  of mass), used as documented.

## Deviations from sources

None.

## Correctness and tests

- `WorkholdingTest` "a dovetail's fixed flank and centre locate the stock (#338)": a one-piece
  dovetail with flanks 12.317 and 12.883 mm from its mount axis. Self-centring holds it 0.283 mm
  off the axis and, on a rotary mount, says so; flank A fixed on a rotary mount takes a 24.634 mm
  tenon centred on the axis with no warning; a typed width still wins; flank B fixed takes 25.766
  mm, wider than the modelled opening, and is refused; a picked bore centres it whatever the
  mount; a centre outside the fixed flank is refused; the fields round-trip and are written only
  when set.
- "a slot stays at its pin when a fixed flank locates another width (#338)".
- The chuck-on-A test checks `onRotaryMount` on the A axis and standing on the table.
- `PatternsTest` "a copy about the 4th axis that does not land the part on itself is a warning
  (#338)": a 2 × 180° Rotary pattern warns "instance 2 lands the part 0.566 mm from the first"
  with the part 0.283 mm off the A axis, and not with it on the axis.
- `LegacyFormatTest` "version 4 workholding templates open": self-centring, no centre, written
  without the new fields.

## Known limitations

- The centre is taken along the dovetail's X only: a dovetail whose centre is off it along the
  dovetail (Y) holds the stock that far along, set by the setup's shift.
- A Rotary pattern on a part that is not meant to land on itself under the turn (the copies cut
  different features by design) warns too; it is a warning, not a refusal.
- How far a one-piece fixture's clamp flank closes is not known, so a tenon much narrower than the
  modelled opening is not refused.
