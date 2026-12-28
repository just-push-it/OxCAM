# The MASSO G3 posts: `masso-g3-mill` and `masso-g3-lathe`

OxCAM has two built-in posts for the MASSO G3 controller:

- `masso-g3-mill` is for 3-axis mills and routers, a 4th axis (A), and 5-axis trunnion tables
  (A/C or B/C kinematics, written as A and B). It has no tool centre point control.
- `masso-g3-lathe` is for MASSO's lathe mode, with X and Z, diameter programming, constant
  surface speed, feed per revolution and G32 threads.

Their sources are [data/posts/masso-g3-mill.js](https://github.com/just-push-it/OxCAM/blob/main/data/posts/masso-g3-mill.js) and
[data/posts/masso-g3-lathe.js](https://github.com/just-push-it/OxCAM/blob/main/data/posts/masso-g3-lathe.js), built on the
[Fanuc-style base](fanuc-base.md).

OxCAM is not affiliated with MASSO. "MASSO" names the control the output is for.

## Sources

The posts' syntax comes only from MASSO's online documentation at
[docs.masso.com.au](https://docs.masso.com.au), read in December 2026. Only the G-code syntax
facts were taken, paraphrased
([IP policy](https://github.com/just-push-it/OxCAM/blob/main/docs/ip/IP-POLICY.md)). No post
processor was used as a source, MASSO's or anyone else's. The pages used:

| Page | Used for |
|---|---|
| [Supported G-codes](https://docs.masso.com.au/supported-g-codes), and the page of each code: G00, G01, G02, G03, G04, G10, G17, G18, G19, G20, G21, G28, G30, G32, G38.7, G40, G41, G42, G53, G54 to G59, G54.1, G73, G80, G81, G82, G83, G90, G91, G93, G94, G95, G96, G97, G98, G99 | Every G-code the posts write |
| [T](https://docs.masso.com.au/supported-g-codes/t-tool-number), [F](https://docs.masso.com.au/supported-g-codes/f-feed-rate), [S](https://docs.masso.com.au/supported-g-codes/s-speed), [N](https://docs.masso.com.au/supported-g-codes/n-number), [comments](https://docs.masso.com.au/supported-g-codes/comments), [MSG](https://docs.masso.com.au/supported-g-codes/msg-print-message-to-screen), [invalid G-code](https://docs.masso.com.au/supported-g-codes/invalid-gcodes) | Words, comments, messages; lines the control cannot run are skipped |
| [Supported M-codes](https://docs.masso.com.au/supported-m-codes), and the page of each code: M00, M01, M03, M04, M05, M06, M07, M08, M09, M10, M11, M30, M64, M65 | Every M-code the posts write |
| [Rotary Axis Quick Start](https://docs.masso.com.au/quick-start-guides/rotary-axis), [FAQ: 5 Axis Machining](https://docs.masso.com.au/MASSO_FAQ/5-axis-machining) | A and B axes, no C axis, no tool centre point control, rotary feeds in degrees per minute |
| [Manual Tool Changer](https://docs.masso.com.au/wiring-and-setup/tool-changers/mill-tool-changers/manual-tool-changer), [Auto Tool Zero](https://docs.masso.com.au/wiring-and-setup/automatic-tool-length-calibration), [Mill Tool Calibration Steps](https://docs.masso.com.au/getting-started-guides/machining-with-masso/calibrating-tools/mill-tool-calibration-steps) | The tool length is applied at M06, from the tool table or the tool setter |
| [Lathe Quick Start](https://docs.masso.com.au/quick-start-guides/setup-masso-lathe), [Lathe Tool Calibration Steps](https://docs.masso.com.au/getting-started-guides/machining-with-masso/calibrating-tools/lathe-tool-calibration-steps), [Chuck Clamp](https://docs.masso.com.au/wiring-and-setup/setup-and-calibration/chuck-clamp), [MASSO FAQ: About MASSO](https://docs.masso.com.au/MASSO_FAQ/about_masso) | Lathe mode: X and Z only, diameters, the rear-mounted tool convention, tools changed with M06, the chuck |
| [Loading & Running G-Code](https://docs.masso.com.au/getting-started-guides/machining-with-masso/loading-and-running-g-code), [Creating New G-Code Files](https://docs.masso.com.au/getting-started-guides/machining-with-masso/keyboard-and-key-shortcuts/creating-new-g-code-files) | `.nc` files |
| [Work Offsets](https://docs.masso.com.au/getting-started-guides/machining-with-masso/work-offsets), [Center Probing Cycles](https://docs.masso.com.au/getting-started-guides/machining-with-masso/Center-probing-cycles) | Work offsets, probing |

MASSO skips a line it cannot run and carries on
([invalid G-code](https://docs.masso.com.au/supported-g-codes/invalid-gcodes)). A code the
control lacks would therefore be left out without a message, together with the rest of its line,
and the program would keep running. For that reason the posts write only codes MASSO documents,
and refuse what it has no code for.

## The mill post: what the program looks like

```
(BLOCK_POCKET SETUP 1)
G17 G21 G80 G90 G94
(BLOCK_POCKET - SETUP 1)
(POSTED WITH MASSO-G3-MILL 1.0.0 2026-12-14T05:30:50Z)
(FACE TOP)
M05
T1 M06 (D10 FLAT END MILL)
G0 G54 X-7 Y4
S4775 M03
Z10.16
M08
Z5.08
G1 Z1 F573
...
M09
M05
M01
T2 M06 (D6 FLAT END MILL)
G0 G54 X63.2 Y33.2
S7958 M03
...
M09
M05
G91 G28 Z0
G90
M30
```

| What | How | Source |
|---|---|---|
| Start and end | The program's name as a comment, then the safe start `G17 G21 G80 G90 G94` (`G20` in inches); `M30` at the end. No `%` and no program number: MASSO documents neither | Comments, G17, G20/G21, G80, G90, G94, M30 |
| Numbers | No trailing point (`X10`, `F100`), as in MASSO's examples; 3 decimals in mm, 4 in inches | G00, G01 |
| Comments | In parentheses, never nested | Comments |
| Tools | T1-T100 only (other numbers are MASSO's lasers, torches and other heads): others are refused, as are tools above the machine's capacity. `M05`, then `T<n> M06`, T before M06 | T, M06 |
| Tool length | No `G43`: MASSO applies the length at M06 from the tool table, or from the tool setter with Auto Tool Zero. The approach is a plain rapid to Z | M06, Auto Tool Zero, Manual Tool Changer |
| Work offsets | 1-6: `G54`-`G59`; 7-106: `G54.1 P1`-`P100`, declared in the manifest. The machine's **Work offsets** count limits them | G54 to G59, G54.1 |
| Spindle | `S<rpm> M03` / `M04`, `M05` | S, M03, M04, M05 |
| Coolant | `M08` flood, `M07` mist, `M09` both off. Other coolants (air blast, through the spindle, air through the spindle, MQL, vacuum or a dust collector) go on and off with `M64 P<n>` / `M65 P<n>` when you give the auxiliary output they are wired to (options); otherwise they are refused | M07, M08, M09, M64, M65 |
| Arcs | `G2`/`G3` with I/J/K (always incremental), at most 180° per block, XY/ZX/YZ, helical. MASSO's R works only up to 90°, so R is never used | G02, G03, G17-G19 |
| Dwell | `G4 P<milliseconds>` | G04 |
| Canned cycles | `G81`, `G82` (P in milliseconds), `G83` (Q), with `G99`; `G80` before each new cycle, as MASSO requires. Other cycles: see below | G80-G83, G98, G99 |
| Cutter compensation | `G41`/`G42` without D (MASSO uses the tool table's diameter), `G40` on the operation's lead-out line, as MASSO's lead-out after G40, with X and Y both; the retract follows. Refused: a compensated cut that does not end with a lead-out line longer than the cutter's radius, measured between the coordinates as written (set the operation's **Lead line length**), one where taking the compensation off along that line would cut the part (choose another start point), a compensated cut whose tool has no diameter (with **Wear** or **Inverse wear**, where the tool table holds only the wear, the lines can be any length and the diameter is not needed), and, while compensation is on, a move that changes Z, A or B (a ramp, a tab, a helix) or an arc out of the XY plane. Only with the `cutterCompensation` option, since it is part of MASSO's optional Advanced portfolio | G40, G41, G42 |
| Reference returns | Before the table turns without a tool change: `G91 G28 Z0` / `G90`, or `G53 G00 Z0`. At the end: see `endPosition` | G28, G53, G30 |
| Stops | `M01` before each tool change after the first. A G-code stop insert writes `M00` or `M01` with its message; the next cut turns its coolants on again, and off those it does not want | M00, M01 |
| Raw G-code inserts | Written as typed, then the safe start again; the next cut's coolants: off first, then on | |

### Canned cycles

| Operation's cycle | Posted as |
|---|---|
| Drill | `G81` |
| Drill with dwell | `G82 P<ms>` |
| Peck (full retract) | `G83 Q<peck>`. With a peck reduction or a dwell: moves |
| Chip break | Moves, peck by peck, as the simulation plays them. MASSO's `G73` always retracts 1.0 mm between pecks, where OxCAM's chip break retract is a parameter (0.5 mm by default) and its program check reads `G73` with that default, so the post does not write `G73` |
| Bore (feed out), bore with dwell, bore with spindle stop | Moves: MASSO documents no boring cycle |
| Fine bore, back bore | Refused: they need spindle orientation, which MASSO does not document |
| Tapping (any) | Refused: MASSO documents no tapping cycle, and moves cannot reverse the spindle |

MASSO's `K` (repeat the hole) is never written.

### 4th axis and 5-axis trunnions

MASSO has A and B rotary axes and no C axis
([5 Axis Machining](https://docs.masso.com.au/MASSO_FAQ/5-axis-machining)). The post writes:

| Machine | Axes in the program |
|---|---|
| `mill4_a` (4th axis) | A |
| `mill5_table_ac` (A/C trunnion) | A, and the C axis as B |
| `mill5_table_bc` (B/C trunnion) | B, and the C axis as A |

Set up the trunnion's axes on MASSO to match. The back-plot check (`--verify`) reads the letter
back as C. The mill post's `verify` is `oxcam:fanuc`'s `millVerify` with these letters (`axes`);
the lathe post's is `latheVerify` with G94 and G95 feed per minute
and per revolution.

MASSO does no kinematics and has no tool centre point control. For 4- and 5-axis toolpaths
OxCAM therefore writes machine positions (`multiAxis: "machine"`), valid only for the tool
lengths they were posted with and the pivot of the machine they were posted for. The program says
so before each simultaneous toolpath:

```
(NO TCP: VALID ONLY FOR T5 GAUGE LENGTH 50 MM)
(AND THE PIVOT OF THE MACHINE IT WAS POSTED FOR)
```

Moves that turn a rotary axis are `G93` inverse-time moves with F in every block, as MASSO
requires. Rapids stay `G00`, which G93 allows. Arcs, canned cycles and the end of the program
return to `G94` first. Indexing (3+2) is `G0 A.. B..` after Z is raised.

MASSO's M10/M11 clamp the rotary table, but they share the chuck clamp's output and its
interlock: the spindle cannot start while the clamp is open
([M10](https://docs.masso.com.au/supported-m-codes/m10-chuck-or-rotary-table-clamp-on)). The mill
post therefore never writes them.

### Probing

MASSO's G-code probing finds the centre of a bore from inside (`G38.7`, which touches in X and
in Y) and writes a work offset from where the probe then is (`G10 L2.1 P<n>`, or
`G10 L20.1 P<n>` for an extended offset). The post writes a probing operation that sets a work
offset's X, Y or XY from a bore whose nominal centre is at 0 on those axes, then raises the probe
straight up out of it:

```
(PROBE BORE CENTRE: SET G55 XY)
G1 Z-5 F1000
G38.7 F100
G10 L2.1 P2 X0 Y0
G1 Z5 F1000
```

- The moves into the feature are plain `G1` moves at the positioning feed: MASSO has no protected
  move that stops when the probe touches.
- G38.7 probes until it touches or reaches a soft limit, then stops at the centre.
- The post writes no code to switch the probe on, and warns about it. If yours needs one, write it
  in [`probeOn`](fanuc-base.md#probing) in your own copy of the post.
- Give the probe its own tool number so Auto Tool Zero does not try to measure it
  ([Auto Tool Zero](https://docs.masso.com.au/wiring-and-setup/automatic-tool-length-calibration)).

Every other probing cycle is refused: feature checks, surfaces, webs, pockets (G38.7 would also
search across the slot, where it may be open, and alarm at a soft limit), bosses, corners, and
centres not at 0. Use MASSO's probing screen for those.

### Mill options

Set them in the Post Process dialog, with **Configure...** next to **Post** on the setup page, or
with `--option name=value` on the command line.

| Option | Default | Effect |
|---|---|---|
| `units` | `mm` | `inch`: G20, 4 decimals for lengths, 2 for feeds |
| `lineNumbers` | off | N10, N20, ... (optional for MASSO, and ignored when running) |
| `optionalStop` | on | `M01` before each tool change after the first (MASSO stops only with Optional Stop on, Ctrl+O) |
| `toolMessage` | off | `MSG T<n> <tool name>` (34 characters at most) before each tool change, shown on MASSO's screen while it waits at the M01 |
| `zUpBeforeToolChange` | off | `G53 G00 Z0` before each tool change, as MASSO suggests for multi-head machines |
| `homeWith` | `G28` | How Z is raised before the table turns without a tool change: `G91 G28 Z0` / `G90`, or `G53` for `G53 G00 Z0` |
| `endPosition` | `Z home` | `Z home` (`G91 G28 Z0`), `Z then X Y home` (then `G28 X0 Y0`), `parking position (G30)` (the parking position on MASSO's F4 screen) or `stay` |
| `unwindRotary` | off | At the end, `G91 G28 A0` (and `B0`): the rotary axes go back to 0 within one turn, with Z home: after the end position, or before `G30`, which leaves Z at its own parking height. Refused with `stay`, which leaves Z where the last cut ended |
| `partLoop`, `partCount` | `end`, 1 | `repeat`: `M30 L0`, the program runs again until stopped; `count`: `M30 L<partCount>` |
| `cutterCompensation` | off | The control has cutter compensation (MASSO's Advanced portfolio): G41/G42 are written, and G40 is in the safe start. Off: an operation that compensates in the control is refused. MASSO's rules then apply: XY moves only while it is on, linear lead-in and lead-out longer than the cutter radius |
| `airOutput`, `throughToolOutput`, `airThroughSpindleOutput`, `mqlOutput`, `vacuumOutput` | 0 | The auxiliary output (1-16) each coolant is wired to, switched with M64/M65 P; 0: none, and the coolant is refused |

## The lathe post

```
(SHAFT LATHE)
G18 G21 G90 G95
(SHAFT - LATHE)
(POSTED WITH MASSO-G3-LATHE 1.0.0 2026-12-14T05:32:25Z)
(FACE)
M05
T1 M06 (CNMG 120404)
G0 G54 Z6
G97 S1989
G96 D3000 S200
M03
X42
M08
X34 Z2
Z0
G1 X-1.8 F0.2
...
M09
M05
G91 G28 X0
G28 Z0
G90
M30
```

| What | How | Source |
|---|---|---|
| Axes | X and Z; X is a diameter. Written as for a rear-mounted tool (+X away from the operator), as MASSO asks: MASSO turns X round for a front-mounted tool by its tool table | Lathe Quick Start |
| Tools | T1-T100, `M05` then `T<n> M06`; the tool table holds each tool's X and Z, so there are no offset words | Lathe Quick Start, Lathe Tool Calibration Steps, M06 |
| Work offset | G54-G59 (Z; MASSO's lathe has no X work offset) | Lathe Tool Calibration Steps, G54 to G59 |
| Feeds | `G95` feed per revolution (`G94` per minute while the spindle stands still) | G94, G95 |
| Spindle | `G97 S<rpm> M03`. Constant surface speed: `G97 S<rpm>`, then `G96 D<max rpm> S<m/min>` (ft/min in inches), then `M03`. MASSO's G95 does not follow the speed G96 sets: it uses the S given before G96. The post therefore gives the operation's reference speed there, and the feed per minute is the one OxCAM computed from it | G95, G96, G97 |
| Threads | `G32 Z<end> F<pitch>`: along Z only. A thread whose diameter changes (a taper, or a pull-out at the end) is refused, since G32 does not take X | G32 |
| Holes on the axis | Moves: MASSO documents no lathe canned cycles. Tapping is refused | |
| Arcs | `G2`/`G3` with I and K in G18 | G02, G03, G18 |
| Chuck | `M11` opens, `M10` closes, for a bar pull. MASSO interlocks the chuck with the spindle | M10, M11, Chuck Clamp |
| End | `G91 G28 X0`, `G28 Z0`, `G90` (X first, then Z), or `G30`, then `M30` | G28, G30, M30 |

### Lathe options

| Option | Default | Effect |
|---|---|---|
| `units` | `mm` | `inch`: G20 |
| `lineNumbers` | off | N10, N20, ... |
| `optionalStop` | on | `M01` before each tool change after the first |
| `endPosition` | `X then Z home` | `parking position (G30)` or `stay` |
| `partLoop`, `partCount` | `end`, 1 | `repeat`: `M30 L0`; `count`: `M30 L<partCount>` |
| `airOutput` | 0 | The auxiliary output of an air blast (M64/M65 P); 0: air blast is refused |

### What MASSO's lathe does not have

MASSO's lathe mode controls X and Z only. Its documentation says that C axes, spindle indexing
and live tooling are not supported
([Lathe Quick Start](https://docs.masso.com.au/quick-start-guides/setup-masso-lathe)). It
documents no lathe canned cycles, no nose radius compensation (G41/G42 work in the XY plane
only), no bar feeder and no sub-spindle. The lathe post refuses operations that need any of
these and names what is missing: live tools, polar and cylindrical interpolation, tapping, tool
nose radius compensation in the control, probing, bar feeding and sub-spindle work.
