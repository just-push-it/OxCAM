# DL-0145: Soft jaws in a vise, cut to the part

- **Status:** implemented
- **Module:** libs/document (`SoftJaws.hpp`, `SoftJawSolids.cpp`, workholding templates, setups,
  `setup.generate_soft_jaws`), libs/cad (`regionSolid`, `solidsOf`), apps/oxcam-gui (Workholding
  Library, the setup's workholding window, the model page)
- **Patent gate:** low (citation only) by the author's reading of the risk table: the outline of a solid,
  2D offsets and boolean cuts, as DL-0069 for lathe jaws. Generating jaws from the part is new
  automation, so the change carries `needs-patent-review` for the review group. Not reviewed, and no
  search done (the policy leaves searching to the group).
- **Author(s):** OxCAM contributors

## Problem

A second side is often held in soft jaws milled to the part. The jaws had to be modelled in CAD, and their
setup, stock and zero made by hand (#558).

## Approach

- **The vise** (workholding format 7) has `soft_jaws`: its two jaws are blanks. Each jaw face must be a
  picked datum. The solid that has the face is the blank (`softJawSolid`): vise files usually have the jaw,
  the body and the bolts in one file. The rest of the file stays in the pose of both setups, drawn and
  checked (`PosedPart::withoutSolid`). In the setup that holds the part, the view draws the finished jaws once, where the vise holds them, and
  not their model where it was cut. The model's eye hides them there (a model's own page shows them where they were cut, DL-0096), and a pick on them is the model's
  face (`SceneModel::of`). A clearance closes the moving jaw off where it was cut. A WCS origin on it is
  where the vise holds it (`originReference`). Everything else picked on a model is where the model is, so
  the jaw takes no other picks while it is off its model. A vise has soft jaws or parallels, not both: soft jaws give the part
  its floor. The vise closes square to the first jaw's face, as every vise does (DL-0146).
- **The setup** (project format 13) has `soft_jaws`: gap, clearance, corner relief and, once generated, the
  jaws' model. The finished jaws' model keeps what it was cut from: the part and where it was in the jaws,
  both blanks (file and solid), the three settings and the blanks' model. The setup that cuts them has
  `cuts_jaws`.
- **The jaws' frame:** X along the closing direction, Z up, the origin on the jaw tops in the middle of the
  gap, which is the middle of the part's outline.
- **The pocket.** The part below the jaw tops is cut into slabs at the heights where its outline changes.
  Seen from above, the part's outline over the floor of each level is one 2D region without its holes. Each
  region is offset by the clearance, extended toward the gap so that the jaw pulls straight back, given
  corner relief, and cut out of the blank as an upright prism. Arcs found in the outline stay arcs.
- **Floors.** A flat that faces down has a floor when some of it is outside the outline of what is below it.
  The ceiling of a recess in the underside has none, as no jaw goes in there. A face that slopes belongs to
  the floor under its foot, found by going down over the faces next to it: a chamfer that starts at the
  bottom is all in the lowest outline, so another flat part way up it leaves no ledge. A chamfer on a flange
  starts at the flange's flat and belongs to that floor.
- **Notches.** A recess can open to the side through a notch in the underside. The pocket goes straight past
  one up to 3 mm wide: the jaw left in it is found by shrinking and growing the jaw's outline by half
  of that. A slot that goes all the way up to the jaw tops is not touched, as walls too thin to hold are
  left to the user.
- **One wall.** A lower outline takes the lines and arcs of the one above where it runs along it, and what is
  cut out of a jaw is one body with its steps. Two walls fitted on their own can be a thousandth of a
  millimetre apart, and with a clearance the cut then left needles and missing pieces.
- **Full depth.** A clearance puts a round of its own radius where a shoulder runs into a rounded corner, and the
  two rounds touch without crossing. A cut between solids can then take nothing away and report no error; a
  fuzzy tolerance or another order does not help (#643). The volume of what is cut out follows from the
  outlines, so it is compared with that. Where it is off, it is cut again with rounds of up to 1 mm radius, or
  the clearance, in the lower outlines as lines within 0.001 mm, the accuracy the outlines are fitted to. Jaws that were right are
  cut as before. Then the finished jaw is looked at from above in many places on each floor, and a floor at
  another depth is refused.
- **Generated again with the same settings**, the jaws keep their file only if they come out the same shape.
  Jaws that an earlier version cut otherwise are made again.
- **Corner relief** opens inside corners sharper than the cutter's radius with a circle of that diameter
  that touches the corner's tip. What is too narrow for the cutter is widened to it. The circle is exactly
  the cutter's size. The 2D pocket then stops up to 0.3 mm short of the tip, in its toolpath and not only in
  the simulation; a 2D contour on the floor's edges cuts the corner clean.
- **Where things stand.** The part's setup has the finished jaws closed on the part: each has moved in from
  where it was cut by the clearance. The vise's body is in the same place in both setups, and the new
  setup's zero is the part setup's. Its stock goes through the stored stock of DL-0143. A member may have a
  direction typed in the library that is not square to the jaws (DL-0146). The finished jaw then goes along
  the jaws, or up or down, with it as the vise closes from the gap onto the part. The pocket has no room for
  that, so with a clearance such jaws are not generated, and ones cut before the direction was changed are
  out of date.
- **Out of date.** The jaws never change on their own. What they were cut from is compared with what they
  would be cut from now; when it differs the vise keeps its place and the pose has a warning, which the
  setup page shows and every toolpath of the setup carries. Generating again replaces both models in one
  undo step, with picks followed as for a dovetail blank (DL-0113).
- **Settings are used or refused** (ADR-0013). Nothing is trimmed to fit: a part wider than the jaws, a
  pocket through a blank's back or bottom, a blank cut in pieces, a jaw with nothing upright to hold and a
  gap of no more than twice the clearance are refused with a message. So is a jaw in one solid with the
  body, known by the face not being on one solid or by the solid reaching past the middle of the gap. Back
  and bottom are checked at each place of the pocket, as a blank may be hollow behind or below.
- **Stops** (#578, project format 14) are faces of the part, none by default. The fixed jaw is the one whose
  face's member does not move as the vise closes; when both move it is the first. The jaw comes in by the
  clearance to hold the part, so its pocket has the part's own outline, moved by the clearance towards the
  jaw's back, along the stop. Only what the clearance opened beyond the face is filled in: the strip outside that outline
  within twice the clearance of the face, carried on past the face's ends until it runs into the wall beside it. So
  there is no notch where a flat end meets a round, and nothing of the part is ever covered. With no
  clearance nothing is filled in. A stop is refused when it is not upright, has nothing below the jaw tops, faces
  along the closing direction within 1 degree, or when the finished jaw has no wall against it: at
  points 0.2 mm apart along it, one must be on a wall of the pocket where the cut jaw has material at a height the
  face has too. So a notch or bolt hole in the blank that takes all of the wall is refused, and one that takes
  part of it is not. A wall narrower than the spacing (up to 0.4 mm) can be missed, and the stop refused: it
  would not locate a part, and a check for any touch at all also took a round end that the wall only runs past.
  The window then highlights the stop on the part, and picks.
- **Solid behind an overhang** (#578). The jaws are cleared behind an overhang to pull straight back, so a
  stop there has no wall. If keeping the jaw solid at that face alone would give it one, the refusal says so
  (`SoftJawStopError::overhang`): the window asks, and commands take `keep_solid`. The choice is saved with the
  stop and is off by default; without it nothing is cut differently. With it, the cleared spots that touch the stop's line are left in the
  jaw, whole, at each floor. The part is where it was cut at first and moves in by the clearance c as the vise
  closes, away from such a wall, so the pocket holds the part's outline swept over that move and the wall has the
  part's size where it was cut: closed, it is c times the closing component of the face's normal away. The
  finished pockets are checked for that sweep at each floor and all those below it, which also means the part lifts straight out;
  if one fails the jaws are refused. The other jaw has to pull back past the part and is always cleared, as are both when both move.
- **Reliefs one by one** (#578, project format 15). `reliefs` holds only what the user changed: the part's upright edge or its round
  at the corner, the cutter's diameter, and optionally the face beside it whose wall alone is cut. Every other
  corner is cut as before, and with none changed the cut takes the same path through the code as before. A
  corner's place in the pocket is matched to the part by the edge or round nearest to it, within what the
  clearance can move it. Into one wall, the circle is moved along that wall until it just touches the line of the
  other, so the wall kept is whole up to the corner. A wall that is not at the corner is refused.
- **A relief at no corner of the part.** A stop's wall has no clearance and the line the jaw is cleared along
  behind an overhang has, so where they meet the pocket has a step as high as the clearance, with a relief of
  its own. It has the name of the corner between the stop and the overhang; otherwise a place within 1 mm of an
  edge or round has that one's name. This only names it: the walls are cut as before.
- **The list** is found by the same steps as the cut, without the solids: each circle that takes something out,
  one row for a corner that several floors share, and each spot cleared behind an overhang, with the faces of the
  part there. It is found on a worker while the window stays in use, also where the cut would refuse a stop.
  `solid` holds the faces the jaw stays solid at that are no stops: those keep the clearance.
- **A changed relief that takes a stop's wall** is refused, naming both. One that leaves a jaw no upright side
  to hold the part by is cut, with a warning: the user asked for it. A relief whose edge or face is gone is refused
  until it is picked again or removed.
- **Reliefs added** (#578). An edge where the part goes in is a point of the jaw. Which it is comes from the triangles
  with a side on that edge: above or below it, a wall may go on past. What is cut off is the piece of the jaw at
  the tip that a straight line parts from it, between the places where each wall is the size away from the tip.
  `walls` holds the part's face, the depth, `from` and `to` along the face seen from above (all of its height, so they do
  not change with the grip depth), and `start`, the end they are measured from, as a point of the part. The strip
  is the depth square off the jaw's own wall, which with a clearance is not the part's, and only where the
  jaw has that wall: not where it is cleared, nor on another floor. At an outside corner of the part it goes on
  by the clearance, flush with the wall beside it. With a corner relief of diameter d the pocket and the strip together are
  opened by a disc of d/2 (all wall reliefs at once, so two side by side are one), which leaves the arc that cutter leaves in each inside corner and nothing where the
  strip runs out into the open; shallower than d/2, the disc sits partly in the pocket. When the disc doesn't get
  to the strip's depth, the largest that does is used.
  Both are cut from the pocket before the corners are relieved, so neither moves the other.
- **Stops followed.** A stop on a replaced model is followed or reported as every pick is (DL-0005); one that is not found is
  kept, and generating asks for it to be picked again.
- **A flat moving jaw** (#578) has at each floor a rectangle from the gap to the furthest the outline, with
  its clearance, reaches between the jaw's ends, and out past both ends. Corner relief has nothing to do there, and
  the part may be longer than the jaw. The part must touch the finished jaw's wall somewhere, if only along
  one line as a bar does: a notch in the blank that takes all of that is refused. A flat of the part that reaches no further into the jaw than what
  is below it, such as one that overhangs only at the ends, gets no floor there. The vise must have a jaw that stays put: with two that move, both set the part, and a
  flat one is refused.
- **What new jaws start with** (#578, workholding format 8). A vise may have its usual gap, clearance and
  corner relief. A setup takes them when it first uses the vise.
- **Bolts** (any other solid of the vise that is in the checks and stands in a jaw) may not be in a pocket,
  with 0.001 mm for contact. The refusal names the deepest grip depth that is clear: the pocket goes up by
  as much as the bolt reaches in, then the depth between that and the last one that reached is halved, as a
  shallower pocket can be narrower. Each depth is worked out with the part placed for it. The depth is
  rounded down as shown and the jaws are cut at it before it is named. The grip depth itself is never
  changed.

## Sources

- Shop practice: jaws clamped on a spacer and milled to the part's outline.
- The 2D boolean and offset operations are geom2d's, as for pockets (DL-0007); the solids are OpenCASCADE
  prisms and boolean cuts (its reference documentation).

## Correctness and tests

- **`SoftJawsTest`:** eleven combinations of parts and settings. The finished jaws do not overlap the part
  where it sits, while it is lifted out or while a jaw pulls back; and they do as soon as the part moves
  0.05 mm into a wall or a floor. Floors under a hub and its flange; a plate with chamfers, a round, a step
  and a recess with a notch across the chamfer, in four directions with and without clearance and relief: no
  ledge, no needles, closed; the relief against a cutter; each
  refusal; generating, undo, saving and opening; each change that puts them out of date; generating again
  with a pick followed; the commands; soft jaws with parallels refused; a 2D contour's toolpath reaching the
  relieved corners and the ends of the walls at the gap; corners of parts and tabs narrower than the cutter.
- **Bolts:** a bolt reached, the same vise at the depth the message names and just below it, bolts just past
  the part's ends with and without clearance, and a part whose outline shrinks as it is held less deep.
- **Made-up vises:** jaws as models of their own; jaw plates, bolts and a slide in the two bodies, with
  nothing overlapping in either setup; and a jaw in one solid with the body. With a longer moving jaw, whose
  face's middle is 10 mm further along, each finished jaw keeps its place on its member from the gap to the
  part.
- **`SoftJawStopsTest`:** four parts, each jaw as the fixed one, two clearances, with and without relief, a stop on
  either end and on both, the moving jaw to shape and flat: neither jaw overlaps the part held, while closing or lifted;
  moved 0.005 mm onto a stop it is in the jaw, and without one it has the clearance. A round part; each
  refusal; a zero picked on the stop's wall, reopened and generated again; a replaced model with
  the face renumbered and gone; a self-centring vise; the commands; the starting values.
- **`SoftJawReliefTest`:** what is listed, with and without clearance; a corner's own size against jaws cut with
  that size everywhere; into either wall, at square and slanted ends, with and without a stop: the wall kept is
  whole and the part's corner has the cutter's room; solid at a face that is no stop; the refusals and the warning;
  the commands, saving and opening, and a replaced part. A point cut off between flat and round walls; a wall
  cut at several depths, by the exact area with and without the cutter's radius, too short for it, all of it between a
  point and an inside corner, on a round part, all the way round; a stop that loses its wall. Ribs and undercut ends beside a taller wall, a freeform wall that comes back beside
  itself, an ellipse all the way round, a flat wall in two faces, and either face beside a groove.
- **`LegacyFormatTest`:** a version 13 project with generated jaws and a version 7 vise open, the jaws up to
  date and with no stop; a version 12 project and a version 6 vise open, and write nothing about soft jaws.
- **`gui.soft_jaws`:** both windows.

## Known limitations

- Walls are upright. A leaning side is held at its widest.
- The part's bottom edges are not relieved for a cutter's corner radius.
- The gap is always in the middle of the part, and floors are always the part's own.
- Stock left on the part, empty bolt holes right through the jaws and walls too thin to hold are not checked.
- A jaw in one solid with a slide that ends short of the middle of the gap is taken as the jaw.
- One part in each pair of jaws. No operations are made.
- The 2D pocket treats a floor's edge at the gap as a wall and leaves a wedge at each end of it, inside the
  part's outline. The manual says how to cut them with a 2D contour.
