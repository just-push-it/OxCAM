# The Haas-style mill post: `haas-classic-mill`

`haas-classic-mill` is a built-in post for Haas-style mill controls. It is written for the
classic control and suits the Next Generation Control too. It handles 3-axis mills, a 4th axis
(A) and 5-axis trunnion tables (A/C or B/C), without tool centre point control. Its source is
[data/posts/haas-classic-mill.js](https://github.com/just-push-it/OxCAM/blob/main/data/posts/haas-classic-mill.js), built on
[`FanucMill`](fanuc-base.md).

OxCAM is not affiliated with Haas Automation. "Haas" names the control the output is for.

## Sources

The post's syntax comes only from these controller manuals (syntax facts only, paraphrased;
[IP policy](https://github.com/just-push-it/OxCAM/blob/main/docs/ip/IP-POLICY.md)). No other
post processor was used.

- *Haas Mill Operator's Manual*, 96-8000 Rev Y, December 2009 (classic control): program
  format, the G- and M-code references, and the 4th/5th axis programming notes.
- *Haas Mill Programming*, Productivity Inc / Haas Factory Outlet, revised 05/25 (Next
  Generation Control): work offsets, program structure, G93.
- *Haas Mill Operator's Manual*, 96-8000 Rev L, June 2005 (classic control), pp. 130-135: G73
  and G83 with I, J and K, G73 with Q and K, P in seconds, Settings 22 and 52.
- *G84 Tapping*, Haas application note AP-602 X1, April 2016: G84's words (no peck depth) and
  peck tapping by repeating G84 deeper at the same X/Y with Setting 133 on.

## No tool centre point control

The control does not move the tool tip when the table turns. For 4- and 5-axis toolpaths OxCAM
therefore writes machine positions (the manifest's `multiAxis: "machine"`): X, Y, Z are where
the machine axes go once the table has turned. Each such program is valid only for:

- the tool lengths it was posted with (each tool's *gauge length* in the tool library), and
- the pivot of the machine it was posted for (its kinematics in the machine library).

The program says so in a comment before each simultaneous toolpath:

```
(NO TCP: VALID ONLY FOR T5 GAUGE LENGTH 50. MM)
(AND THE PIVOT OF THE MACHINE IT WAS POSTED FOR)
```

If you move the tool in its holder or post for another machine, post again. 3+2 (indexed)
toolpaths are not affected: the table turns, then the tool moves along Z as usual.

A toolpath through the singular tool axis (vertical, on an A/C table) cannot be written as
machine positions. The table would turn half a revolution within a short move, far above the
machine's feed. Posting refuses and gives the move's feed. Tilt the tool axis away from vertical,
or use a post with tool centre point control.

## What the program looks like

```
%
O01000 (BRACKET SETUP 1)
G00 G17 G21 G40 G49 G80 G90 G94
(BRACKET - SETUP 1)
(POSTED WITH HAAS-CLASSIC-MILL 1.0.0 2026-10-25T14:03:07Z)
(FACE TOP)
T1 M06 (FACE MILL 50)
G00 G90 G40 G49
G54 X-30. Y10.
S3000 M03
G43 H1 Z15.
M08
...
(POCKET)
M09
M05
M01
T2 M06 (END MILL 10)
G00 G90 G40 G49
...
G91 G28 Z0.
G28 Y0.
G90
M30
%
```

| What | How |
|---|---|
| Program number | `O` and five digits (1 to 99999, else refused); O09000-O09999 (macro programs) give a warning |
| Comments | In parentheses, cut to the control's 80 characters |
| M codes | One per block |
| Work offsets | 1-6: G54-G59; 7-105: `G154 P1`-`P99` (P1-P20 are also G110-G129), declared in its manifest; the machine's **Work offsets** count limits them (16: G154 P1-P10); more: refused |
| Tool numbers | Above the machine's tool capacity: refused |
| Tool change | `T M06`, then the safe-start block `G00 G90 G40 G49` |
| Z return before the table turns (3+2) | `G91 G28 Z0.` / `G90` (or `G00 G53 G49 Z0.`); both cancel the tool length offset, so the approach applies `G43 H` again |
| Arcs | I/J/K, at most 180° per block, XY/ZX/YZ, helical |
| Dwell | `G4 P` in seconds with a decimal point (`P0.5`) |
| G-code inserts | A stop's message is a comment cut to 80 characters, then `M01` or `M00`; raw G-code as the [Fanuc base](fanuc-base.md) writes it. After a stop, the coolants that were on are turned off when the next operation does not want them (M01 with the switch off leaves them on); after raw G-code, every coolant the next operation does not want is turned off with its own code |
| Canned cycles | G81, G82 (P seconds), G83 and G73 (Q, and P always stated: it carries over), G84, G74, G85, G86, G89 (P always stated); G99 returns. Fine boring is moves (M19 at the operation's angle, the shift, the rapid out): G76 orients at the control's own angle |
| Peck options | Declared in `cycleFeatures`: a peck reduction is `I<first peck> J<reduction> K<minimum>` instead of Q (G83 and G73), a chip break's cumulative depth `Q K<depth>` (G73), and a dwell at the bottom P. A reduction and a cumulative depth together, or a chip break retract other than 0.5 mm (the control's Setting 22), are posted as moves. Setting 22 is also G83's re-entry gap, taken to be 0.5 mm as in the simulation |
| Tapping F | The spindle speed as S writes it (whole rpm) times the tap's pitch, with up to 4 decimals, so that F / S is the pitch (the feed-to-speed ratio is the lead): `S319` with a 1.5 mm tap is `F478.5`, not the operation's 477.94 rounded. In inches a pitch with no exact decimal is rounded to 4 decimals: `S318` with a 1.5 mm tap is `F18.7795` |
| Peck tapping | G84 takes no peck depth: `G99 G84 X Y Z<first peck> R F`, then `X Y Z<next>` for each peck down to the bottom, every peck measured from R (G74 left-hand). The control taps a hole again only with Setting 133 (Repeat Rigid Tap) on, so peck tapping is refused unless `repeatRigidTap` is on |
| Coolant | Flood M08/M09, air blast (auto air gun) M83/M84, through-spindle M88/M89 (before the spindle speed), air through the spindle (tool air blast) M73/M74; mist: see the options; MQL and vacuum are refused. A set goes on in its order, each coolant off with its own code (DL-0116) |
| Simultaneous 4/5-axis | G93 inverse time, F in every block; no rapids: every move of the toolpath is a G1 move ([positioning moves](#positioning-moves-of-simultaneous-toolpaths)). G94 before the next per-minute feed (a line, an arc, a canned cycle or a probing move) |
| Rotary brakes | Released (M11 4th axis, M13 5th) just before the first G93 move, engaged (M10, M12) after the toolpath |

## Positioning moves of simultaneous toolpaths

Between the cuts of a 4- or 5-axis toolpath the tool lifts, goes back over the part and comes down.
The post writes these moves as G93 G1 blocks, never G0, so that all the axes arrive together.

- **One block for each straight move.** OxCAM's toolpath has a move around the part as many short
  steps. Steps on one straight line in the machine's axes (X, Y, Z and the rotary ones) are one
  block. The lift, the move across and the descent stay blocks of their own, in that order. Steps
  that are not on one line, as on a trunnion where both rotary axes turn, are written one by one.
- **F from the positioning feed.** F is `positioningFeed` divided by the length of the move, as for
  the cutting moves. The length is that of the tool tip's path over the part, so it includes the arc
  the tip goes round when A, B or C turns. A move that only turns a rotary axis has the length of
  that arc.
- **No faster than the machine.** The control stops with an alarm at a G1 move an axis is too slow
  for. A positioning move therefore takes at least as long as X, Y and Z need at the machine's
  **Max feed**, and every axis at its **Max rate** where it has one (machine library). When a max rate slows the
  returns, the posting window says so: "Returns are slowed to A's max rate, 300 deg/s". Cutting moves
  keep the operation's feeds.
- `positioningFeed` is at most the machine's max feed. The field sets a higher value back to it.
- F is never above the largest the control takes in an F word (83800, or 8380 in an inch program).

```
G93 Z25.08 F2089.382
X-97.947 A-1082.014 F100.
Z20.002 F1969.142
```

Before version 0.6.0 the option was `positioningTime`, a time for each step. A value of it saved in
a setup, a machine or your defaults is not used: set `positioningFeed` instead.

## Options

Set them in the Post Process dialog, with **Configure...** next to **Post** on the setup page, or
with `--option name=value` on the command line.

| Option | Default | Effect |
|---|---|---|
| `units` | `mm` | `inch`: G20, 4 decimals for lengths, 2 for feeds |
| `lineNumbers` | off | N10, N20, ... |
| `optionalStop` | on | `M01` before each tool change after the first |
| `safeStartAfterToolChange` | on | `G00 G90 G40 G49` after each tool change |
| `homeWith` | `G28` | `G53`: Z returns with `G00 G53 G49 Z0.` (and Y with `G53 Y0.`) |
| `homeYAtEnd` | on | Return Y at the end of the program |
| `mistCoolant` | `refuse` | The control has no mist code: posting a mist operation is refused unless you choose `shower M07` or `flood M08` |
| `fifthAxisLetter` | `C` | `B`: an A/C trunnion's rotary platter is written as B (as some Haas-style trunnions name it). The back-plot check (`--verify`) reads C, so use it without `--verify` |
| `rotaryBrakes` | on | Release and engage the brakes around simultaneous toolpaths (off: the control releases and engages them each block, pausing) |
| `repeatRigidTap` | off | Setting 133 (Repeat Rigid Tap) is on: peck tapping is posted as repeated G84/G74 blocks. Off: peck tapping is refused |
| `positioningFeed` | 12700 mm/min (500 in/min), or the machine's max feed if that is lower | The feed of the [positioning moves](#positioning-moves-of-simultaneous-toolpaths) of simultaneous toolpaths, in mm/min in an inch program too, from 1 to 100000 |

These two are set per operation, on the operation's page. The hole operations do not have them,
since canned cycles have no contour to smooth:

| Option | Default | Effect |
|---|---|---|
| `smoothness` | control default | `rough`, `medium`, `finish`: `G187 P1`/`P2`/`P3` for the operation; back to the control's with `G187` |
| `cornerRounding` | 0 | `G187 E`: the largest corner rounding, in program units, up to 100 (0: the control's setting) |
