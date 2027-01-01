# DL-0151: 2D contours cut a floor's walls and keep their leads off the whole part

- **Status:** implemented (#656)
- **Module:** strategies (`Contour`), document (`Generate`), cad (`SubShape`), geom2d (`PathOps`)
- **Patent gate:** low; containment tests, drop-cutter heights and edge classification
- **Author(s):** OxCAM contributors

## Problem

A review of 2D contours on test parts found five things.

1. Leads were checked against the outline followed only. Around an island 16 mm from the pocket's wall
   the lead-in cut 10 mm deep into that wall.
2. A picked floor was one outline with one side, told from its longest edge. A step's floor was cut all
   round, through its own walls, and bosses on a floor were not cut.
3. In control started with no lead line, and the tool cut into the wall where G41 came on (DL-0142).
4. The tool went straight down beside a square tab at the cut feed, into uncut metal.
5. `fitArcs` lets a line take in points within the tolerance, so a straight wall's line ran on into the
   next corner and was up to 0.005 mm off along the wall. The vertical lead arcs, square to it, then left
   the XZ or YZ plane and could not be written as G2 or G3.

## Approach

**Leads and the whole part.** `ContourParams::partTip` gives the height the tool's tip drops to on the
part at a position: a `DropCutter` on the setup's model, with the operation's own cutter made 0.015 mm
smaller so that touching is not cutting, and smaller by a negative stock to leave. A point of a lead is
clear where that height is not above it. In computer and with Wear that is checked on the program; In
control where the tool's centre really goes: its radius inside the programmed arc, and along the line while
the offset comes on. This is on top of the checks against the outline.

A Bottom set below the picked edges cuts into the floor there on purpose, so the leads may cut that floor
too, up to the height of the edges followed (ADR-0013), and no wall above it.

**Where a closed outline starts.** With Start point on Automatic the start stays the middle of the longest
straight, if every lead fits there at its set size. Otherwise other places are tried: the middles of the
straight segments, longest first, then more places along them, then along the arcs, starting where they run
along X or Y. The first where everything fits is used. If none does, the start stays and the leads are
halved, as before. Tabs are placed after that; where the widest gap between them has no room for the leads,
other places clear of the tabs are tried.

**Walls of a floor.** `cad::floorWalls` joins the picked floors that share an edge, and sorts the edges
around each by the face on the other side: a wall where that face goes up (a wall, a draft, a fillet at the
foot), open otherwise. Then

- a wall all round is a closed outline cut inside, with the bosses in it as islands;
- bosses on a floor that is open somewhere are closed outlines cut outside;
- other walls are open contours, with the tool on the floor's side.

On a floor open somewhere, each pass is cut only where it keeps its distance from all of that floor's walls
(`ContourParams::walls`), so the tool does not enter a passage it does not fit in. A closed outline whose
last pass runs all round keeps its holding tabs then too: an earlier pass cut in stretches goes over the
same tabs (DL-0080). Where a stretch ends on or beside a tab, its leads are at the tab's height. A face with nothing
rising from it, and one facing down, are cut around as before. So is a face with a side of its own from the
gear button: the side is the whole outline's.

**In control's line.** While not set, Lead line length follows the tool: 0.55 of its diameter with In
control, 0 otherwise. A 0 in the operation stays 0 (ADR-0013) and is said in a warning.

**Straight lines.** `geom2d::fitArcsKeepingLines` fits arcs as `fitArcs` does, but a line replaces only
points in line with each other to the rounding of an offset (3e-6 mm), and it starts a closed path at its
longest line: a path given from a point inside a corner would leave a short line beside the wall.

All of it is for 2D contours. Chamfers share `contour` and turn it off (`checkWholeLeads`, `keepLines`);
traces, pockets and 3D roughing still fit their lines within the tolerance.

## Limits

- The cut itself is not checked against the rest of the part when edges or walls are picked: around a wall
  nearer to another one than the tool is wide, or with radial passes that reach another wall, it still cuts
  that wall.
- Bottom is one height for everything picked, so a shallower floor picked with a deeper one is cut to the
  deeper. The leads there do not add to it: they are made smaller or left out, with the warning.
- The path drawn before generating shows the cutter at the usual start, also where the leads move it.
