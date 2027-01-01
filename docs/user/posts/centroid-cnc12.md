# The Centroid CNC12 posts: `centroid-cnc12-mill` and `centroid-cnc12-lathe`

OxCAM has two built-in posts for Centroid's CNC12 control software (Acorn, AcornSix, Oak,
Allin1DC, Hickory and the other CNC12 controls):

- `centroid-cnc12-mill` is for 3-axis mills, and for a 4th axis (A) as machine positions with
  inverse-time feeds.
- `centroid-cnc12-lathe` is for 2-axis lathes, with X as a diameter (or a radius) and the C axis
  on and off. A driven tool needs your machine's codes.

Their sources are [data/posts/centroid-cnc12-mill.js](https://github.com/just-push-it/OxCAM/blob/main/data/posts/centroid-cnc12-mill.js) and
[data/posts/centroid-cnc12-lathe.js](https://github.com/just-push-it/OxCAM/blob/main/data/posts/centroid-cnc12-lathe.js), built on
[`FanucMill` and `FanucLathe`](fanuc-base.md). CNC12's G-code is Fanuc-like, and the posts change
what differs.

OxCAM is not affiliated with Centroid. "Centroid" and "CNC12" name the control the output is
for.

## Sources

The posts' syntax comes only from Centroid's two operator's manuals, as downloaded from
centroidcnc.com in December 2026 (syntax facts only, paraphrased;
[IP policy](https://github.com/just-push-it/OxCAM/blob/main/docs/ip/IP-POLICY.md)). No post
processor, Centroid's or anyone else's, was used.

- [MM] *Centroid CNC12 Mill Operator's Manual* (`centroid-cnc12-mill-operator-manual.pdf`).
- [LM] *Centroid CNC12 Lathe Operator's Manual* (`centroid-cnc12-lathe-operator-manual.pdf`).

Section numbers below are the manuals'.

## The program

| What | Output | Source |
|---|---|---|
| File | `.cnc`, the extension CNC12 gives its programs and subprograms (`Oxxxx.cnc`) | MM 11.2.6, 12.25; LM 8.2.4 |
| Start and end | No `%` lines (the manuals have none). Comments naming the program, project, setup and post; the safe start; `M30` at the end | MM 13.19; LM 10.19 |
| Comments | `; TEXT`: `;` comments to the end of the line. Parentheses are not comments on CNC12 (they group expressions) | MM 11.2.13, 11.2.14; LM 8.2.13 |
| Program number | Off by default. The option writes `O` and four digits (`O1000`); numbers above 9099 are refused, since CNC12 extracts O9100-O9999 as subprograms | MM 11.2.6; LM 8.2.4 |
| Line numbers | Off by default; `N10`, `N20`, ... with the option. Optional on CNC12 | MM 11.2.5; LM 8.2.3 |
| M codes | One per line: CNC12 permits only one M-function per line | MM 13.2; LM 10.2 |
| Units | `G21` (mm) or `G20` (inch), by the option | MM 12.8, 12.9; LM 9.7, 9.8 |
| Dwell | `G4 P<seconds>`, with a decimal point | MM 12.4; LM 9.4 |
| Arcs | `G2`/`G3` with I, J, K from the arc's start (incremental, CNC12's default), in G17, G18 or G19, helical arcs included; split at 180° | MM 12.3, 12.7; LM 9.3, 9.6 |

The mill's dwell in seconds assumes Parameter 2 bit 2 is off (its default; on, CNC12 reads
dwells as milliseconds), and its I/J/K from the arc start that bit 0 is off (MM 15.7.4).

## `centroid-cnc12-mill`

| What | Output | Source |
|---|---|---|
| Safe start | `G17 G21 G40 G49 G80 G90 G94` (the option turns it into just the units code) | MM 12.7-12.9, 12.15, 12.16, 12.28, 12.39, 12.43 |
| Tool change | `; T1 <name>`, `T1 M6`. M6 itself takes Z home and stops the spindle and coolant | MM 11.2.11, 13.9 |
| Length offset | `G0 G43 H1 Z..` on the first approach after the change | MM 11.2.4, 12.16 |
| Cutter compensation | `G41`/`G42 D<tool>`, `G40` | MM 11.2.1, 12.15 |
| Work offsets | `G54`-`G59`, and `G54 P1`-`G54 P12` for WCS 7-18 (an extra-cost CNC12 option: give the machine 18 work offsets in the machine library) | MM 12.22 |
| Spindle | `S<rpm> M3` (`M4` reverse), `M5` | MM 11.2.10, 13.6-13.8 |
| Coolant | `M8` flood, `M7` mist, `M9` off. CNC12's default M7 and M8 each turn the other off, so an operation with both is refused; the manual has no code for air blast or through-spindle coolant, so those are refused too | MM 13.10-13.12 |
| Optional stop | `M1` before each tool change after the first, by the option (off) | MM 13.4 |
| Rotary axis (A) | 3+2: `G0 A..`. Simultaneous moves: machine positions, `G93` with the axes that move and `F<1/min>` in every block (G1 stays modal), `G94` before the next per-minute move | MM 12.41, 12.43 |
| Rotary clamp | With the option (off), `M11` before the A axis turns and `M10` after it (after an index, or at the end of the operation) | MM 13.13, 13.14 |
| Z home before indexing, and at the end | `G91 G28 Z0.`, `G90`; at the end, by the option, also `G28 X0. Y0.` | MM 12.11 |
| Program end | `M30` | MM 13.19 |

CNC12 reads G93's F as the inverse of the move's time in minutes, unless Parameter 56 bit 3
makes it seconds (MM 15.7.41). Keep that bit off. CNC12 also has G93.1 (a velocity scrubber for
smoothed inverse time) and rotary-feed slaving (Parameter 2 bit 3); the post does not use them.
Moves are machine positions, so a program with simultaneous rotary moves is valid for the machine
and tool lengths it was posted for.

The post is for 3 axes and A only. CNC12's 5-axis modes (G43.3, G43.4, G68.1, the
triangular-rotary parameters) are for its tilt tables and articulated heads, which need machine
kinematics OxCAM's mill machines do not describe.

### Canned cycles

The manifest declares `drill`, `dwell`, `peck`, `chip_break`, `tap`, `tap_left`, `bore` and
`bore_dwell`. OxCAM writes the other cycles, and these with settings CNC12's cycles do not
take, as moves, except peck tapping, `fine_bore` and `back_bore`, which are refused (below).

| Cycle | Output | Source |
|---|---|---|
| Drill | `G99 G81 X Y Z<bottom> R<plane> F` | MM 12.28, 12.32, 12.45 |
| Drill with dwell | `G82 .. P<seconds>` | MM 12.34 |
| Peck (full retract) | `G83 .. Q<peck>`; the gap it rapids back down to is the control's Parameter 83 | MM 12.35 |
| Chip break | `G73 .. Q<peck>`; the retract is the control's Parameter 73, taken to be OxCAM's 0.5 mm: other distances are moves | MM 12.29 |
| Tap, left-hand tap | `G84`/`G74 .. F`; the spindle turns M3 (M4 for G74) before. F is the spindle speed as S writes it (whole rpm) times the tap's pitch, with up to 4 decimals, so that F / S is the pitch: `S319` with a 1.5 mm tap is `F478.5` ([Fanuc base](fanuc-base.md), `cycle`). With the *rigid tapping* option, `Q<lead>` on every tapped hole (Q is not modal for rigid tapping, so each hole is written in full) | MM 12.30, 12.36 |
| Bore, bore with dwell | `G85`, `G89 .. P<seconds>` | MM 12.37, 12.38 |
| Next holes of a cycle | `X Y` | MM 12.28 |
| End | `G80` | MM 12.28 |

Posted as moves: pecks with a reduction, a cumulative depth or a dwell (G83's dwell is L, and G73
has none) and `bore_stop` (there is no G86).

These are refused, so choose another cycle or another post:

- Peck tapping: CNC12 has no such cycle, and plain moves cannot reverse the spindle. Use
  ordinary tapping.
- `fine_bore` and `back_bore`: as moves they orient the spindle to the operation's angle, and
  CNC12 has no code for that. M19 is a machine macro with no default action that turns the
  spindle to its preset position (MM 13.16). G76 shifts by the Parameter 136 angle, which the
  post cannot see, and there is no G87.

The back-plot reader (`--verify`) takes a Q on G84 for a peck depth, so leave the `rigidTapping`
option off when verifying a program.

### Probing

CNC12's probing commands in a program are the protected-move M-functions (MM 13.41). The post
writes a probing cycle's moves with them, one axis a block, as the manual's format
`Mnnn/<axis><position> P<input> F<feed>`:

- positioning moves: `M125 /X.. P<input> F<fast feed>`, Z first when it rises, last when it
  falls;
- measuring moves: `M115 /X.. P<input> F<measure feed>`, along one axis (a measuring move along
  two is refused).

The `probeInput` option is the PLC input the probe is on (negative: the input opens on contact).
Its default, 0, stops on any configured probe device (CNC12 5.20 and later). As on the
[generic posts](fanuc-base.md#probing), what the probe measures is not used: a feature check
writes its moves and says the check is not made, and a cycle that sets a work offset is refused.
The post writes no code to switch the probe on, and warns about it.

### Mill options

Set them in the Post Process dialog, with **Configure...** next to **Post** on the setup page, or
with `--option name=value` on the command line.

| Option | Default | Effect |
|---|---|---|
| `units` | `mm` | `mm`: `G21`; `inch`: `G20`, 4 decimals for lengths, 2 for feeds |
| `lineNumbers` | off | `N10`, `N20`, ... |
| `programNumber` | off | A program number line, `O` and four digits (1 to 9099; others are refused) |
| `safeStart` | on | `G17 G40 G49 G80 G90 G94` with the units code at the top. Off: the units code alone |
| `optionalStop` | off | `M1` before each tool change after the first |
| `homeAtEnd` | `Z` | The reference return at the end: `Z`, or `Z, then X and Y` |
| `rigidTapping` | off | Rigid tapping is on at the control: `Q<lead>` on every tapped hole |
| `rotaryClamp` | off | `M11` before the A axis turns and `M10` after it |
| `probeInput` | 0 | P of M115/M125, from -80 to 80 |

## `centroid-cnc12-lathe`

| What | Output | Source |
|---|---|---|
| Safe start | `G18 G21 G40 G80 G99`. On the lathe G90 and G92 are turning and threading cycles, so the program never writes them: it is absolute X/Z throughout | LM 9 (G-code table), 9.34, 9.35 |
| Tool change | `; T1 <name>`, `T0101`: tool and offset row, a tool change when the tool number changes | LM 8.2.9 |
| X | A diameter (Parameter 55 = 0, CNC12's default), or a radius with the *X* option set to `radius` (Parameter 55 = 1). I is a radius either way | LM 9.3.2, 11.7.46 |
| Arcs and nose compensation | G2/G3 and G41/G42 as CNC12 asks: as seen on a lathe with the tool post at the rear, which is how OxCAM's X/Z coordinates give them | LM 9.3, 9.15 |
| Spindle | `G97 S<rpm> M3`; constant surface speed `G50 S<max rpm>`, `G96 S<m/min or ft/min> M3`; `M5` | LM 9.16, 9.36, 10.6-10.8 |
| Feeds | `G99` per revolution; `G98` per minute while the spindle is stopped (a bar pull) or a driven tool turns | LM 9.37, 9.38 |
| Work offsets | `G54`-`G59`, `G54 P1`-`G54 P12` (option) | LM 9.19 |
| Threads | One `G32 X Z F<lead>` per pass, as OxCAM cuts them (the G76 and G92 cycles are not used) | LM 9.13 |
| Coolant | As on the mill | LM 10.10-10.12 |
| Chuck, for a bar pull | `M11` open, `M10` close (options) | LM 10.13, 10.14 |
| C axis | `M51` on, `M50` off (options; often customised by a machine's `mfunc50/51` macros) | LM 10.21, 10.22, 11.20 |
| Home and end | `G28 U0.`, `G28 W0.` (the G28 point is CNC12's tool change position), `M30` | LM 9.10, 10.19 |

### Lathe cycles

The manifest declares `peck`, `tap` and `tap_left`:

- peck drilling on the axis: `G83 X0. Z<bottom> R<plane> Q<peck> F` (LM 9.31), its re-entry
  gap the control's Parameter 83;
- tapping: `G84 X0. Z R F` (LM 9.32); a left-hand tap is `M29 P1` before it and `M29` (back to
  right-hand, CNC12's start-up mode) after it (LM 10.18). With the *rigid tapping* option,
  `Q<lead>` on the tapping line.

Other drilling, boring and reaming on the axis is posted as moves. A fine bore is refused
before the post on a lathe (it needs an oriented spindle stop), so the post never writes M19,
a machine macro that takes no angle (LM 10.16).

### Live tooling

The lathe manual documents the C axis (M51, M50) but no code for the driven tool: machines do
that with their own macros. A live tool operation is refused until you set your machine's codes,
as on the [generic lathe](fanuc-base.md):

- Milling and drilling with a driven tool need `liveToolOn` and `liveToolOff`.
- Taps with a driven tool, along Z or across the part, need the live-tap blocks for their
  direction and hand. The post never writes `G84` for such a tap, because the spindle G84
  reverses is the main spindle.
- Polar and cylindrical interpolation need their own blocks.

The post does not write a sub-spindle's work (CNC12's lathe manual has none). The manual has no
code for a bar feeder either, so bar feeding is refused until you set `barFeederOn` and
`barFeederOff`.

### Lathe options

| Option | Default | Effect |
|---|---|---|
| `units` | `mm` | `mm`: `G21`; `inch`: `G20` |
| `xMode` | `diameter` | X in the program: `diameter` or `radius` (Parameter 55) |
| `lineNumbers`, `programNumber`, `optionalStop` | off | As on the mill |
| `rigidTapping` | off | `Q<lead>` on the tapping line |
| `cAxisOn`, `cAxisOff` | `M51`, `M50` | The C axis on and off |
| `liveToolOn`, `liveToolOff` | empty | Your machine's codes; `{rpm}` in `liveToolOn` is the speed |
| `liveTapAxial`, `liveTapRadial`, `liveTapAxialLeft`, `liveTapRadialLeft` | empty | Your machine's blocks for a live tap along Z or across the part, right and left hand, with `\|` between blocks and `{rpm}`, `{lead}`, `{x}`, `{y}`, `{z}`, `{c}`, `{r}` |
| `polarOn`, `polarOff` | empty | Your machine's blocks for polar interpolation |
| `polarY`, `polarXDiameter` | `Y`, on | The letter for Y in polar interpolation, and whether X is a diameter there |
| `wrapOn`, `wrapOff` | empty | Your machine's blocks for cylindrical interpolation; `{r}` is the radius and `{d}` the diameter |
| `wrapLetter`, `wrapDegrees` | `C`, on | The letter for the way around, and whether it is in degrees (off: a length on the cylinder) |
| `chuckOpen`, `chuckClose` | `M11`, `M10` | The chuck, for a bar pull |
| `barFeederOn`, `barFeederOff` | empty | Your machine's blocks |

## Checking the output

Both posts declare `verify`, so `oxcam-cli project post ... --verify` reads their programs back
(`oxcam:fanuc`'s `millVerify` and `latheVerify`, which take `;` comments and dwells in seconds).
The back-plot reader assumes diameters, so verify lathe programs in diameter mode. Dry-run a new
post on the machine before cutting.

## G-code inserts

A [G-code insert](nc-program.md#g-code-inserts)'s stop is `M00`, and an optional stop is `M01`
(the optional stop switch decides). Each has its message as a `;` comment before it (MM 13.3,
13.4; LM 10.3, 10.4). The control stops the spindle and coolant there, and the program turns them
on again before the next cut.

Raw G-code is written as typed, one block a line. After it the post knows nothing of the
control's modes and writes its safe start again. On the mill this is always the full
`G17 G21 G40 G49 G80 G90 G94` (`G20` in inches), even with the `safeStart` option off for the top
of the program. The rotary clamp is taken as on, so the next rotary move releases it (`M11`)
first. On the lathe the safe start is `G18 G21 G40 G80 G99`, and a tap uses the main spindle's
`G84` until the next live tool instruction.
