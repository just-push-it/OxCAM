# DL-0106: Fixture hits of multi-axis toolpaths: flagged, not refused

- **Status:** implemented
- **Module:** libs/toolpath (`FixtureHit`, `Toolpath::fixtureHits`, `expandCycles`,
  `moveBeforeExpansion`, `transformed`), libs/sim (`FixtureCollision::contact`), libs/document
  (the multi-axis fixture check in `generateIn`, `FixtureHits.hpp`, `lowerSetup`), libs/agent
  (the generate report), apps/opencam-gui (`PropertyPanel` issues box, `MainWindow::toolpathState`,
  `MainWindow::showFixtureHit`, `SimulationPanel::simulate`), libs/view (`ToolpathPrs`)
- **Patent gate:** low (citation only). Nothing new is computed: the check of DL-0035 and DL-0100,
  its results kept instead of thrown.
- **Author(s):** OxCAM contributors

## Problem

Multi-axis and wrapped toolpaths cannot be trimmed around the fixtures and workholding as 3-axis
ones are (DL-0034). Since DL-0100 (`kToolpathRevision` 33) the tool assembly is checked along
them with `sim::checkFixtures` at the setup's fixture clearance, and the first place within it
threw: the operation had no toolpath. Issue #100: a wrapped pocket on a 4th axis with an ER40
collet chuck showed "No toolpath" and a sentence with raw WCS coordinates in mm on an inch
project, an internal move number and three generic fixes. The holder came 0.648 mm from the chuck,
closer than the setup's clearance but not touching. With no toolpath the user could not see the
place, the part of the holder, or how close it was, so could not judge the fix.

## Approach

**Kept, not thrown.** The check runs as before (same tool shape, bodies, frame and clearance) but
collects every place, not just the first (`FixtureCheckOptions::maxCollisions` back at its default
of 200). Each becomes a `toolpath::FixtureHit` on `Toolpath::fixtureHits`:

- the move range, `firstMove`..`lastMove`, into the toolpath's own moves (the check runs on the
  toolpath with its canned cycles expanded; `expandCycles(path, keep, &firstOf)` and
  `moveBeforeExpansion` map the expanded moves back);
- the tool part (`"tool"`, `"tool shank"`, `"tool holder"`) and the body's name, as the user gave
  it to the fixture model or the workholding template's part;
- the closest distance found, and the clearance it was checked with;
- `contact`: the part touches or cuts into the body somewhere along it
  (`FixtureCollision::contact`, set when GJK reports an overlap or a zero distance); otherwise it
  only comes within the clearance;
- the point on the body and the tool tip at the end of the first move (the toolpath's frame);
- where it is as the machine turns: `"A"` and the angle of the 4th axis about WCS X that brings
  the tool axis up (`atan2(axis.y, axis.z)`, as `machine::indexAngles` solves Mill4A), or `"C"` and
  the angle about a lathe's spindle where the tool is (wrapped on a lathe), in [0, 360).

`expandCycles` and `transformed` move the hits with their moves (the range grows to cover the
lines an arc became; positions move with the frame; the angle is the setup WCS's and stays). The
generated moves do not change, only what is kept with them, so `kToolpathRevision` stays.

**Cache.** Hits are saved in the toolpath JSON (`"fixture_hits"`, written only when there are
some). A toolpath saved before has none, which is right: one that had any was never generated. The
toolpath cache key needs no change for them: they are a result of the same inputs. They are kept
in mm and put into words only where they are shown, in the display unit then in force.

**Severity.** A place closer than the clearance only is a warning: the toolpath is the user's
decision, the clearance their margin. A contact (touching or cutting into a fixture) is an error.
The project tree shows the operation as a warning or an error accordingly, and its page's box is
amber or red, while the toolpath still shows in the view.

**Posting: a contact is refused.** Two ways were weighed for a toolpath that touches the
workholding: refuse to post it, or post it after an explicit "post anyway" confirmation. We
refuse. A program that drives the holder into a chuck breaks the machine, the tool or the chuck,
and the place is shown, so the user can fix it; a confirmation would be clicked through once and
then routinely, and the CLI and the MCP tools would need a flag that scripts set once and forget.
A body meant to be cut (a sacrificial plate, a soft jaw being bored) is marked not colliding in
its workholding template, which keeps it out of the check altogether (DL-0035). So `lowerSetup`
adds an error naming the operation and the places (`fixtureContactRefusal`) and posts nothing;
hits within the clearance only are added to the post's warnings, each prefixed by the operation's
name, and the program is posted.

**Messages.** `fixtureHitMessages` says the hits in a sentence for the contacts and one for the
places only within the clearance, for example:

> The holder comes within 0.026 in of 'SC96-ER40' (the setup's fixture clearance is 0.039 in) in
> 3 places, the closest at A 112°, X -3.012 in. To fix it: use a longer stick-out or a slimmer
> holder; keep the operation's selection or its range along the rotary axis clear of it; or lower
> the setup's fixture clearance.

> The tool and its shank touch or cut into 'Jaw 1', 'Jaw 2' and 'Jaw 3' in 26 places, the first
> at A 64°, X 0.512 in. To fix it: use a tool with longer flutes or a slimmer shank; or keep the
> operation's selection or its range along the rotary axis clear of them.

It uses the display unit; names the part as the user knows it; gives the rotary angle and the
position along the axis (a 4th axis: X; a lathe: Z), or the tool tip's X Y Z without a rotary
axis, instead of WCS coordinates and a move index; counts the places (the stretches of moves
where any part is too close, overlapping ones as one); keeps "comes within" apart
from "touches or cuts into"; and lists only the fixes that apply: stick-out and holder for the
holder, a slimmer shank or longer flutes for the shank, the operation's extent always (its range
along the rotary axis where there is one), the clearance only where nothing touches.
`fixtureHitLine` is one place in a list ("Holder 0.026 in from 'SC96-ER40' at A 112°, X -3.012
in"). The related refusals and warnings take the same style: a turning insert or a hole tool on a
lathe near the chuck (`latheFixtureError`: closer than the clearance or touching, checked again
against the ungrown bodies to tell which, in how many places, Z and Ø in the display unit, the
clearance fix only when nothing touches), and the flute and shank warnings of 5-axis finishing
and swarf (`strategies::Context::unit`; those two operation types' cache key includes the display
unit, as their warnings are written with it).

**Showing them.** The operation page's box lists the sentences and up to 20 places as links. A
link shows the simulation of the operation's setup (simulating it when it has none of its current
state) at the end of the hit's first move: `SimulationPanel::simulate(setup, nullopt, operation,
startMove)`, the move counted in the toolpath with its cycles expanded, as the simulation plays it.
The simulation checks the fixtures itself without a clearance (DL-0035), so a contact is also one
of its collisions and "Stop on collision" (#75) stops there; a place only within the clearance is
not a collision of the simulation. The 3D view draws each hit's moves over the toolpath, thick, red
for a contact and amber otherwise, with a ball at the tool tip where it starts (`ToolpathPrs`).

**The CLI and the MCP tools** (the generate report): each hit with its range, part, body, distance,
clearance, contact, position, tip, rotary angle and place; the sentences; and whether there is a
contact. The text report prints the sentences as errors (with a contact) or warnings. Posting
reports the refusal like any other error.

## Alternatives considered

- **Post anyway, after a confirmation.** See above: refused for a contact; the clearance-only case
  posts with a warning and needs no confirmation.
- **Simulation stops at clearance-only places too.** That needs the simulation's collisions to
  carry a clearance and would show places that are no collision as collisions. The links go there
  instead.
- **Messages formatted at generation, kept as warnings.** The display unit is not part of the
  toolpath key, so a change of unit would show stale text, and the GUI could not link the places.

## Tests

- `test_toolpath` "fixture hits follow their moves through cycles, frames and JSON": the move
  ranges through `expandCycles` (a drill cycle becoming four moves) and `transformed` (an arc
  becoming lines under a tilt), `moveBeforeExpansion`, positions moved with the frame, the JSON
  round trip and a toolpath saved without them.
- `test_sim` "the tool assembly against fixtures": within the clearance only is not a contact, a
  pass into the jaw is, with and without a clearance.
- `test_document` "a chuck on a 4th axis turns with A, and wrapped toolpaths keep clear of it":
  the rotary pocket into the chuck generates with hits (contact, A angles, ranges in the
  toolpath), the messages are in inches with the contact's fixes, the JSON keeps them, and posting
  refuses naming the operation; with the bar pulled out of the chuck and a 60 mm clearance, the
  same moves with clearance-only hits, posted with a warning.
- `test_agent` "the toolpath report gives the places a wrapped toolpath runs into the
  workholding": the generate report of the CLI and the MCP tools lists the hits, their place and
  the sentences, and says there is a contact.
- `oxcam-gui-test --fixture-hits-test` (gui.fixture_hits): the chuck on the 4th axis over the
  pocket, the toolpath kept with its hits, an error in the tree, the page's box red with links,
  and a link showing the simulation at the hit's move.

## Amendment: Collision detection and the part (DL-0114, #159)

Keeping the places is what an operation's **Collision detection** does under its default, Avoid /
trim. **Fail** refuses the toolpath at any place, contact or within the clearance, as before this
record, but with the sentences of `fixtureHitMessages` and each place's move (`collisionFailure`).
**Disabled** checks nothing: no places, posted with a warning that the operation's collisions
were not checked.

The shank (where wider than the cutting part) and the holder are now checked against the part
model too, at the operation's holder clearance. Those places are `FixtureHit`s with `part` set and
the part model's name as the body; they are said apart ("the part '<name>'", "the operation's
holder clearance", fixes of their own), and a contact is not posted, as for the fixtures. The
page's box and the tree say what is reached: "the workholding", "the part" or "the part and the
workholding" (`fixtureHitBodies`).
