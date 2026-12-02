# DL-0095: Hole Bottom heights and peck tapping

- **Status:** implemented
- **Module:** libs/document (`HeightRef::HoleBottom`, `applyHoleBottom`, project format version 2),
  libs/strategies (`ParamPlace`, `TapParams::peck`), libs/toolpath (`CycleType::TapPeck`,
  `TapLeftPeck`), libs/post (`Lower`, back-plot, `PostOption::holeOperations`), data/posts,
  apps/opencam-gui (`PropertyPanel`)
- **Patent gate:** low (citation only). Code syntax from controllers' documentation.
- **Author(s):** OxCAM contributors

## Problem

Issue #20. The hole operations set how deep they go on their Settings tab (drilling's and boring's
*Hole depth*, tapping's *Thread depth*, thread milling's *Thread length*, 0 meaning as deep as the
hole), apart from the Heights tab where the other operations set their bottom. A tap had no
cycle choice, so it could not peck, and the post's smoothing options showed on hole operations.

## Approach

**Bottom, per hole.** Drilling, tapping, boring and thread milling have a Bottom height on the
Heights tab. It is measured from each hole's own top (`hole_top`) or bottom (`hole_bottom`, as
deep as the hole goes; a boss's foot for an external thread), so holes at different heights each
get theirs, or from one of the other references (part or stock bottom, part top, WCS zero, a
picked face) for one height for all. New operations go to each hole's bottom. On a lathe's
spindle axis the hole's top is the part's front, as the depths were before.

Generation (`applyHoleBottom`) puts each hole's target depth at its Bottom height. It refuses a
Bottom height above a hole's top, naming the hole. A tap and a thread mill stop at a hole's
bottom, as they did, and a warning says so when the Bottom height is below it.

**Breakthrough** sits next to Bottom and applies to through holes while the Bottom height is
measured from each hole's bottom, at it or below it; the panel shows it only then. Drilling's
*Depth* (full diameter or tip) is next to it: it decides which point of the drill reaches Bottom.

**Migration.** Project format version 2. A version 1 operation's depth becomes its Bottom height:
N below each hole's top for N, each hole's bottom for 0 or none. The Bottom height the panel had
written for hole operations was not used then and is replaced. The holes come out as they did,
except a tap with a breakthrough whose depth reached a through hole's bottom: it now stops at the
bottom (kToolpathRevision 30).

**The cycle on the Cutting tab.** A strategy parameter says where the editor shows it
(`ParamDef::place`): drilling's cycle, peck depth and dwell and tapping's cycle and peck depth on
Cutting, with the speeds and feeds; Breakthrough and Depth on Heights. The Settings tab is left out
when nothing is on it, so the hole operations show it only for a post's options.

**Peck tapping.** Tapping's cycle is *Rigid* or *Peck*, with a peck depth (while not set, the tap's
diameter, shown in the field). A peck tap is its own cycle type, `tap_peck` (`tap_left_peck` for a
left-hand tap, see DL-0071): the tap feeds in a peck at a time from the R plane and reverses out to
it after each. Plain moves cannot reverse the spindle, so a post that does not list the type
refuses it, and so does generating, before posting: the setup's post must list it. The Fanuc-style
mill posts write `G84`/`G74` with `Q`, the peck depth, which a control with its peck tapping on
takes; the Haas-style and lathe posts do not list it.

**Smoothing.** The smoothing options on hole operations were the Haas-style post's operation
options (`G187`). An operation option can say `holes: false`: hole operations do not offer it and
the post gets its default for them.

## Sources

- Fanuc-style controller programming manuals, for the `G84`/`G74` `Q` word of peck tapping
  (syntax facts only).

## Deviations from sources

None.

## Correctness and tests

`ProjectTest` (a frozen version 1 project, `tests/fixtures/project-v1`, opens with the equivalent
Bottom heights), `GenerateTest` (Bottom per hole at two heights, from the top, from the bottom
with and without breakthrough, at one height, refused above a hole's top; peck tapping generated,
posted, and refused for a post without it), `HoleOpsTest` (the peck tapping cycle and its
expansion), `PostTest` (G84/G74 with Q and the back-plot), `EngineTest` (`holes`), and the GUI
checks `gui.hole_*` and `gui.contour_post_smoothing`.

## Known limitations

Peck tapping on a lathe (spindle or live tool) is refused by the lathe posts, which do not list it.
