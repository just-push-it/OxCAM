# DL-0115: Hole cycles: names, peck options and what a post declares

- **Status:** implemented (#185: names and peck options; the boring cycles)
- **Module:** libs/strategies (`drill`), libs/toolpath (cycle IR and expansion), libs/post
- **Patent gate:** low (citation only); standard peck drilling cycle semantics
- **Author(s):** OxCAM contributors

## Problem

Drilling's cycles were named by Fanuc G-codes, which differ between controls and between posts
(a post may write any cycle as moves). Its peck cycles had only a peck depth: no peck reduction,
no full retract after a cumulative depth, a hidden 0.5 mm chip break retract, and a dwell shown
only for the dwell cycle although Haas-style controls dwell at the bottom of a peck too (#185).

## Approach

**Names.** The cycles are named by what they do: Drill (rapid out), Drill with dwell (rapid
out), Chip break (partial retract), Peck (full retract), Tap, Bore / ream (feed out); Tapping
offers Rigid tap and Peck tap. The stored ids (`drill`, `dwell`, `chip_break`, `peck`, `tap`,
`bore`, `rigid`, `peck`) are unchanged.

**Options**, each shown only for the cycles it changes:

| Option | Cycles | Default |
|---|---|---|
| Peck depth | Automatic, Peck, Chip break | the tool diameter (as before) |
| Peck depth reduction | Automatic, Peck, Chip break | 0: every peck the peck depth |
| Minimum peck depth | with a reduction | a quarter of the tool diameter; never above the peck depth |
| Cumulative peck depth | Chip break | 0: never |
| Chip break retract | Chip break | 0.5 mm (the old constant) |
| Dwell | Automatic, Drill with dwell, Peck, Chip break | 0 |

A hidden option does not change the toolpath: Drilling reads it only where it applies.

**Expansion** (simulation, and posts that do not take the cycle). Pecks are measured from the R
plane, as before. Peck n (from 0) is `max(peck − n·reduction, minimum)`, the last one cut short
at the bottom. A peck cycle goes back to the R plane after each peck and comes back down to 0.5
mm above the previous depth. A chip break backs off by its retract after each peck; with a
cumulative depth, once the pecks since the tool was last at the R plane add up to it, it goes
back to the R plane instead and comes back down as a peck cycle does. Both dwell at the bottom
of the last peck before going back up.

**What a post declares.** A cycle lists the features it uses (`toolpath::featuresOf`):
`peck_reduction`, `cumulative_peck`, `cumulative_reducing_peck` (both at once), `peck_dwell` and
`chip_break_retract` (a retract other than 0.5 mm). A post takes the cycle only if its manifest's
`cycleFeatures` declares all of them; otherwise lowering expands it into moves, as it does for a
cycle type the post does not take. So no post writes a cycle different from the one the user
chose. With the defaults a cycle uses none, and posts write what they wrote before.

The chip break retract is a setting of the control (Fanuc parameter, Haas Setting 22), which a
post cannot write. A post declaring `chip_break` is taken to make the 0.5 mm the simulation has
always used; another distance needs `chip_break_retract`, which no built-in post declares.

**Haas-style post.** Declares `peck_reduction`, `cumulative_peck` and `peck_dwell`: G83 and G73
take I (first peck), J (reduction) and K (minimum) instead of Q; G73 with Q and K returns to the
R plane each time its pecks add up to K; P is the dwell at the bottom in seconds. K cannot mean
both, so a reduction with a cumulative depth is written as moves. The back-plot reads these words
back, so the post's verification checks them. The Fanuc base declares none.

**The boring cycles and peck tapping** (second part). Drilling's Cycle list adds:

| Cycle | Type | What it does | Code (posts only) |
|---|---|---|---|
| Peck tap | `tap_peck` (left hand `tap_left_peck`) | as Tapping's Peck tap | G84/G74 Q |
| Boring (dwell + feed out) | `bore_dwell` | feed in, dwell, feed out | G89 P |
| Boring (stop + rapid out) | `bore_stop` | feed in, spindle stop, rapid out | G86 |
| Fine boring (stop + shift before retract) | `fine_bore` | feed in, dwell, oriented stop, shift off the wall, rapid out, shift back | G76 Q P |

Dwell shows for both boring cycles that dwell; Fine boring also shows **Shift** (0.1 mm),
**Shift direction** and **Spindle orientation**, as Back boring's (DL-0083). Their expansion:

- *bore_stop*: the rapid out carries `Move::spindleStop`. Lowering stops the spindle (`spindle`
  0) before it and starts it again before the next move that is not stopped, as it does around
  a back bore's oriented moves.
- *fine_bore*: after the feed in and the dwell, three rapids with `Move::orient` (to the shifted
  bottom, up to the R plane, back onto the axis), so a post that does not take the cycle writes
  M19 at the operation's angle and the shift, and starts the spindle again after.

G76's shift direction and spindle angle are the control's settings (Haas Setting 27 for the
direction, the orientation position of the spindle), which a post cannot see. As with
`back_bore`, a post declares `fine_bore` only for a machine whose settings match the operation's;
the built-in posts do not, so fine boring is always moves with M19 there. `oxcam:fanuc` writes
`G76 Q<shift> [P]` for a post that declares it. The generic Fanuc-style posts and the Haas-style
post declare `bore_dwell` and `bore_stop` (G89 with P, G86 without); the back-plot reads G76 (I,
J; Q's direction is the control's), G86 and G89.

On a lathe, fine boring is refused: the spindle turns the part, and a live tool's spindle cannot
be oriented. Boring with a stop is refused for a live tool (it would stop the main spindle) and
kept on the spindle's axis, where the control stops the part's spindle. Drilling's Peck tap asks
for a post that takes peck tapping when the toolpath is generated, as Tapping's does.

## Sources

- *Haas Mill Operator's Manual* 96-8000 Rev L, June 2005, pp. 130-135: G73 and G83 words (I, J,
  K, P, Q), G73's K-with-Q mode, Settings 22 and 52 (paraphrased).
- The same manual, pp. 131-138: G76 (Q, or I and J, and P; Setting 27), G85, G86 and G89
  (P).
- ISO 6983-1 and P. Smid, *CNC Programming Handbook* (fixed cycles), as DL-0009.

## Deviations from sources

- The manual does not say where G73 comes back down after its full retract; the expansion uses
  the peck cycle's 0.5 mm re-entry gap (Setting 22's default role in G83).
- Setting 52 (extra height above R on the chip-clearing move) is taken to be 0.

## Correctness and tests

- `tests/unit/toolpath/ToolpathTest.cpp` ("peck reduction, cumulative depth, chip break retract
  and dwell"): the moves of a reducing peck, of a chip break with its retract and cumulative
  depth, a peck's dwell, the features of each cycle, expansion of only the cycles a post does
  not take, and the JSON of the new values (left out when unused, so earlier toolpaths read the
  same).
- `tests/unit/strategies/StrategiesTest.cpp`: which option shows for which cycle, the defaults,
  hidden values ignored, the minimum never above the first peck.
- `tests/unit/post/PostTest.cpp` ("peck options"): the Haas-style post's I/J/K, Q K and P words,
  the moves of the Fanuc base, and both read back to the simulated motion.
- `tests/golden/drill_mixed.json` is unchanged.
- Boring cycles: `ToolpathTest.cpp` ("boring cycles") checks the three expansions and the
  stopped spindle's JSON; `StrategiesTest.cpp` ("peck tap and the boring cycles") the options,
  the shift and angle, and the left-hand peck tap; `PostTest.cpp` ("boring cycles") G89/G86 in
  both built-in posts read back to the simulated motion, the spindle stopped and started again
  as moves, fine boring as M19 moves and as G76 Q in a post that declares it;
  `LatheHoleTest.cpp` the lathe's refusal.

## Known limitations

- The Haas re-entry gap and chip break retract are the control's Setting 22; the post cannot
  check it.
