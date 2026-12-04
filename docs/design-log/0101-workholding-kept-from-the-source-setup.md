# DL-0101: Workholding kept from the setup the stock comes from

- **Status:** implemented
- **Module:** libs/document (`Stock::workholdingFromSource`, `linksWorkholding`,
  `workholdingSource`, `keepLinkedWorkholdings`, `posedForSetup`), apps/opencam-gui (setup
  page, workholding dialog, placement dialog)
- **Patent gate:** low (citation only). A change of frame of a rigid body.
- **Author(s):** OxCAM contributors

## Problem

A setup's stock can come from an earlier setup (`StockKind::FromSetup`, DL-0038, DL-0044), but
its workholding could not (issue #69). To go on with the part still clamped as it was (a second
work offset, another WCS, another post or program, or the same vise moved onto a 4th axis or an
angle plate), the workholding, its jaws, up, rotation, shift and travel, the fixtures, the
placement and the machine all had to be set up again. Even then it was not the same: each
setup's workholding is posed around its own stock in its own WCS (DL-0035, DL-0100), so in a WCS
turned or moved from the first, or around what a lathe's first setup left (DL-0044), the jaws
closed somewhere else.

## Approach

**The link.** A setup whose stock comes from an earlier setup may keep that setup's workholding:
`Stock::workholdingFromSource` (`"workholding_from_source": true` in the project's stock object,
written only when set; files without it read as before). It is meaningful only with FromSetup
stock (`linksWorkholding`); the setup it keeps it from is the stock's source
(`workholdingSource`), which may keep its own source's in turn.

**Kept in step.** The linked setup's `workholding` and `fixtures` are the source's, copied into it
by `keepLinkedWorkholdings`, earlier setups first so chains settle in one pass. The document runs
it on every change (`Document::modify`, before the WCS origins are kept, so an origin measured on
the workholding sees it), on reading a project (`projectFromJson`) and on a new document. The
command layer's panel change (`commands::applyChange`) expects the same. So everything that reads
a setup's workholding or fixtures (clearance, the fixture and machine collision checks, the
simulation, the views, the cache keys, the agent's queries) reads the source's, and a change to
the source follows. A setup new since the change began (added, or a duplicate of a linked one)
keeps the machine and placement it was given. The linked setup's own copy is never edited: `setup.workholding` refuses, the
setup page shows it read-only with a note naming the source, and its Set up... opens the source's.
Turning the link off leaves the copy as the setup's own, to edit from there. A setup whose stock
no longer comes from an earlier setup drops the link the same way.

**Where the jaws closed.** The linked setup's workholding is not posed again. `posedForSetup` poses
the source's around the source's stock in the source's WCS, exactly as there (recursively along a
chain), and takes the pose into this setup's WCS with the rigid change of frame
`M = WCS_this^-1 * WCS_source`: the template, each part and the mount datum by `M`; a jaw set's
stop face (measured along the workholding's up from the WCS origin) by `M`'s translation along the
up. In the project frame the workholding is therefore exactly where the source has it, whatever
this setup's WCS: the stock, the part and the workholding are one clamped unit. Soft jaws kept
this way were bored in the source setup; boring them again in the linked setup is refused. The check that a
chuck on a rotary axis turns the stock about its own axis (DL-0100) is made for this setup, with
its own machine and placement, since the unit may now sit on a rotary axis.

**Moving the unit.** The placement (carrier, target, work point or the workholding's mount, offset,
rotation) and the machine stay the setup's own. They place the project frame on the machine
(DL-0037), and the stock, part, WCS and workholding are all in the project frame, so a placement
moves the whole unit and nothing inside it. When a setup becomes linked (or linked to another
source), it starts from the source's machine and placement, placed by the same point of the work:
an unset work point is the source's WCS origin, made explicit, so the unit starts exactly where
the source has it even when this setup's WCS differs. In the placement dialog the click on a
machine face no longer turns a kept workholding's up (DL-0100): the rotation turns the unit.

The WCS, work offset, post, operations, fixture clearance and a lathe's tailstock and steady rest
stay the setup's own.

## Sources

- R. M. Murray, Z. Li, S. S. Sastry, *A Mathematical Introduction to Robotic Manipulation*, CRC
  Press, 1994, chapter 2 (rigid transformations and changes of frame).

## Deviations from sources

None.

## Correctness and tests

`tests/unit/document/WorkholdingLinkTest.cpp` (tag `[keep-workholding]`):

- a mill vise: a second setup on block_pocket, its WCS turned 90 degrees about Z, linked through
  `setup.stock`: the same workholding, fixtures, machine and placement as the first; the same
  travel and opening, and every vise body at the same place in the project; a change to the
  first's grip depth follows; `setup.workholding` on it is refused naming the first; its profile
  generates with the workholding warning, simulates with no fixture collisions, and the toolpath
  generated before the link runs into the jaws; saved and opened again it is the same project, and
  a file without the key reads unlinked; turned off it keeps a copy, posed in its own (turned) WCS,
  which no longer follows the first;
- a lathe chuck (`chuck_project.ocam`): a second setup carrying on in the first's chuck: the same
  travel and part transforms, no "closes on the first stock" warning, and with the first gripping
  27 mm deep the second's finishing stops in front of the jaws and simulates clear;
- the same vise moved onto a 4th axis's faceplate (mount on the faceplate, turned 90 degrees about
  Y): nothing moved inside the vise, the mount is on the faceplate, the vise's up is machine +X,
  no body is behind the faceplate, the first setup stays on the table, and an oriented facing of
  the block's front simulates carried by A with no fixture collisions.

The GUI check `--keep-workholding-test` (`tests/gui`, ctest `gui.keep_workholding`) turns on
"Workholding: same as source setup" on a second setup of the vise project, checks the vise and the
read-only page, saves the window, moves the setup onto the generic 4-axis mill's faceplate, and
saves the simulation there.

No toolpath of an existing project changes: `kToolpathRevision` stays.

## Known limitations

- **Typed rotation.** Clicking a machine face in the placement dialog does not turn a kept
  workholding's unit out of the face (it does turn a setup's own workholding's up, DL-0100); the
  rotation is typed.
- **Fixtures are models placed like the part.** They come along; models of the project that are
  not the setup's fixtures do not.
