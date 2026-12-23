# DL-0139: Positioning moves of simultaneous toolpaths in the Haas-style mill post

- **Status:** implemented
- **Module:** data/posts (`haas-classic-mill.js`), libs/post (`compareBackplot`,
  `BackplotResult::rotary`, `PostOption::limitedByMaxFeed`, NC program version 12),
  libs/document (`postOptionsFor`), apps/opencam-gui (`PostOptionsForm`)
- **Patent gate:** low (citation only)
- **Author(s):** OxCAM contributors

## Problem

A control without tool centre point control runs simultaneous motion in inverse time (G93), where
rapids are not allowed. The post writes every positioning move there as a G93 G1 block, and gave each
one a fixed time, 1 s. A toolpath has a return over the part as many short rapids, so that they
follow it: five returns of a wrapped groove were 635 blocks, ten minutes in the air for 91 s of
cutting.

## Approach

**Joining.** Consecutive rapids are one block when they lie on one straight line in the machine's
axes, all of them: X, Y, Z in mm and A, B, C in degrees. A G1 block moves the axes in proportion, so
the joined block goes through every point it leaves out. `StraightRun` follows the line along the
axis that moves most, in units of its tolerance. Each point narrows, for every other axis, the slopes
a line from the start may have to pass within the tolerance of it. The next point is taken when its
own slopes are within those left, and when it is further along. This costs the same for each point,
however long the run is. The tolerance is half the program's last decimal: what writing a point
rounds it by.

The post looks one instruction ahead (`program.peek()`): any other instruction, or a rapid off the
line, ends the run. The lift, the move across and the descent are therefore blocks of their own.

**Feed.** F is the positioning feed over the move's length. The length is that of the tool tip's path
over the part, which is what the times of cutting moves come from. Machine positions are measured
from where the rotary axes cross, so the post turns them back by the table's rotation (C carried by
A or B, `machine::tableRotation`) and adds up chords of one degree or less. A chord of one degree is
short of its arc by 1.3e-5 of it. F is at most what an F word takes.

**The machine's limits.** The control stops with an alarm at a G1 block an axis is too slow for. At
12700 mm/min the return of the wrapped groove would turn A at 385 deg/s, where the generic 4-axis
mill has 300. A positioning move therefore takes the longest of three times: the tip's path at the
positioning feed, each linear axis's travel at the machine's max feed, and each axis's
travel or turn at its max rate, where it has one. F is rounded down, so that writing it does not make the move faster. The NC program had
the machine's max feed but not the axes' rates; version 12 adds them (`max_rate`, left out when the
machine has none). Cutting moves keep the operation's feeds (ADR-0004); OxCAM already warns about
one above the max feed.

**Saying so.** A number the user set is not replaced quietly (ADR-0013). A number option may declare
`limit: "max_feed"`. Where the machine is known (the Post Process dialog, the machine library), the
option's field sets a value above the max feed back to it as it is typed, with a line that says why.
The post's default is shown no higher than the max feed either. Libraries > Posts has no machine, so
your defaults there may be higher. The post limits what reaches it another way (the command line)
and warns. Whether an axis's max rate is too slow depends on the move, so the post finds out as it writes
and warns once per program.

**Verification.** `compareBackplot` compared the program with the toolpath move by move. Given the
machine, it now also takes one straight move for several rapids. The rotary axes at each rapid come
from its tool axis, followed from one to the next (`machine::axisSolutions`). Every rapid must end on
the program's line within the tolerance, in each linear axis, and within 1e-4 rad in each rotary one;
each further along than the one before; the last where the program's move ends; and with no other kind
of move between them. A move that cuts a corner is still a difference.

**Saved options.** The Post Process dialog saves every option's value in the setup, so projects
posted before have the old option, `positioningTime`. `postOptionsFor` leaves out a setup's or a
machine's value for an option the post does not have, and says so. The post would refuse it.

## Sources

- Haas Automation, *Mill Operator's Manual*, 96-8000 Rev L, June 2005: G93 (F is how many times a
  minute the move could be made), G01 (axes arrive together; an alarm when one is too slow), the
  range of the F word, five-axis programming notes.

## Correctness and tests

`tests/unit/post/MultiAxisPostTest.cpp`: a return of 270 pieces is one block, with its lift and
descent, at the F of a helix; in inches too; a turn of the platter alone has the length of the tip's
circle; moves on no common line stay; a return takes as long as an axis's max rate needs,
which is said once, while the cuts stay the same. `gui.post_defaults` checks the field. Verification refuses a rapid off the line, a turn that
differs, an arc between the same ends, a cut among them, and joined moves that cut a corner. `FixturePostTest.cpp` verifies the
simultaneous fixtures, and that an old option value is left out.

## Known limitations

- The Fanuc-style, Centroid and MASSO posts still write each short rapid as a block.
- OxCAM's displayed time takes these moves at the machine's rapid rate, not at the positioning feed.
- The time comes from the exact positions, and the program writes them rounded to its last decimal, so a
  short move may ask an axis for a speed a few thousandths of a percent above its limit.
