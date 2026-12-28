# The Fanuc-style base posts: `oxcam:fanuc`

```js
import { FanucMill, FanucLathe } from "oxcam:fanuc";
```

`FanucMill` and `FanucLathe` write generic Fanuc-style G-code. The three `fanuc-generic-*`
built-in posts and `haas-lathe` are these classes unchanged, with their own manifests and
options. `haas-classic-mill` subclasses `FanucMill`, and
[its source](https://github.com/just-push-it/OxCAM/blob/main/data/posts/haas-classic-mill.js) is
a worked example. A post for a Fanuc-style control subclasses one of the two, changes settings in
its constructor and overrides the handlers that differ.
Source: [libs/post/js/fanuc.js](https://github.com/just-push-it/OxCAM/blob/main/libs/post/js/fanuc.js).

The module also exports the `verify` dialects `millVerify`, `latheVerify` and `latheLiveVerify`
and the function `verifyDialect`
([reading the program back](writing-posts.md#reading-the-program-back-verify)), and
`coolantsOf(i)`, which gives the coolants of a `coolant` instruction or an operation as a list.

## Settings

Set them in the constructor, after `super(context)`; `programBegin` reads them. An empty
`FanucLathe` cell means the lathe has the mill's value.

| Setting | `FanucMill` | `FanucLathe` | Meaning |
|---|---|---|---|
| `units` | `"mm"` | | `"in"` divides lengths and feeds by 25.4 (put G20 in `safeStart`) |
| `lineNumbers` | `{ start: 10, step: 10, max: 99999 }` | | `null`: none |
| `decimals` | `{ linear: 3, feed: 0, dwell: 3, rotary: 3, feedPerRev: 3 }` | | Digits after the point |
| `tapFeedDecimals` | `4` | | Digits after the point of a tapping cycle's F (see `cycle`) |
| `trailingPoint` | `true` | | `true`: `X10.`; `false`: `X10` |
| `arcFormat` | `"ijk"` | | `"ijk"`: I/J/K from the arc start; `"r"`: R, negative over 180° |
| `maxArcSweep` | `180` | | [deg] Longer arcs are split (lowering already splits at the manifest's `arcs.maxSweep`) |
| `dwellInMilliseconds` | `true` | | `true`: `G4 P500`; `false`: `G4 X0.5` |
| `commentStyle`, `upperComments` | `"parentheses"`, `true` | | As `out.commentStyle` and `out.upperComments` ([output library](output-library.md)) |
| `header` | `["%", "O{program_number} ({program_name})"]` | | Lines without numbers |
| `safeStart` | `"G17 G21 G40 G49 G80 G90 G94"` | `"G18 G21 G40 G80 G99"` | One block |
| `toolChangeBlocks` | `["T{tool} M06 ({tool_name})"]` | `["T{tool2}{tool2} ({tool_name})"]` | |
| `toolLengthOffset` | `"G43 H{tool}"` | `""` | On the lathe the T word applies the offsets |
| `cutterCompOffset` | `"D{tool}"` | `""` | |
| `homeZBlocks` | `["G91 G28 Z0.", "G90"]` | `["G28 U0.", "G28 W0."]` | Written for `home_z`: before the table turns without a tool change |
| `footer` | `["G91 G28 Z0.", "G90", "M30", "%"]` | `["G28 U0.", "G28 W0.", "M30", "%"]` | `"%"` and `""` are lines without numbers |
| `coolantCodes` | `{ flood: "M08", mist: "M07", air: "M07", through_tool: "M88", off: "M09" }` | | The code that turns each coolant on, and `off` (all off). A coolant with no code (`air_through_spindle`, `mql`, `vacuum` unless a subclass gives one) is refused. |
| `spindleCw`, `spindleCcw`, `spindleStop` | `"M03"`, `"M04"`, `"M05"` | | |
| `spindleOrientBlock` | `"M19 R{angle}"` | | Spindle orientation for a back bore played out as moves; `{angle}` in degrees. Controls differ in the word that takes the angle. |
| `tcpOnOffset`, `tcpOffBlock` | `"G43.4 H{tool}"`, `"G49"` | | The tool length offset that starts tool centre point control, and the block that ends it |
| `lathe`, `feedPerRev` | `false`, `false` | `true`, `true` | `lathe`: X as a diameter, G96/G97 spindle, G32 threads. `feedPerRev`: F per revolution of the spindle |
| `feedPerMinute`, `feedPerRevolution` | | `"G98"`, `"G99"` | Lathe only: the codes for feed per minute and per revolution |
| `probeSkip` | `"G31"` | | The skip function the generic probing moves use ([Probing](#probing)) |

Templates take `{program_number}`, `{program_name}`, `{tool}`, `{tool2}` (the tool number in
two digits) and `{tool_name}`; names are cleaned like comments.

`FanucLathe` also reads its machine-specific codes (live tooling, polar and cylindrical
interpolation, the chuck, the bar feeder, the part loop, the sub-spindle) from the post's options
of the same names, such as `liveToolOn` or `chuckOpen`. The table below names them where they are
used.

## What each instruction becomes

| Handler | Output |
|---|---|
| `programBegin` | `header` lines, `safeStart` |
| `operationBegin` | `(OPERATION NAME)` |
| `comment` | The text as a comment |
| `toolChange` | `toolChangeBlocks`; afterwards every axis is written again |
| `workOffset` | The code the manifest's `workOffsets` declares for it (`G54`-`G59` for 1-6 and `G54.1 P<n-6>` above by default), merged into the next block that moves |
| `spindle` | `S<rpm> M03` (`M04` with `reverse`), `M05`; lathe: `G97 S.. M03`, or `G50 S<max>` then `G96 S<m/min> M03` (ft/min with `units: "in"`) |
| `spindleOrient` | `spindleOrientBlock` |
| `liveTool` | Lathe: `G98`, the options' C axis on and live tool on; off: live tool off, C axis off, `G99`. The M-codes are each machine builder's: the `liveToolOn` (with `{rpm}`), `liveToolOff`, `cAxisOn` and `cAxisOff` options, empty on `fanuc-generic-lathe`, where a live tool is refused until they are set. `haas-lathe` starts from Haas's `M133 P{rpm}`, `M135`, `M154`, `M155`. While a live tool is on, arcs are written with R. |
| `polar` | From the `polarOn` and `polarOff` options (blocks separated by `\|`), with `polarY` the letter for Y and `polarXDiameter` whether X is a diameter while it is on; moves there have no C word. `haas-lathe` starts from `G17`, `G112`, `G113`, `G18`, `Y`, radius; `fanuc-generic-lathe` from `G1 G12.1`, `G13.1`, `C`, diameter. |
| `wrap` | From the `wrapOn` and `wrapOff` options (blocks separated by `\|`, with `{r}` the radius and `{d}` the diameter), with `wrapLetter` the word for the way around, and `wrapDegrees` whether it is in degrees or a length on the cylinder. `haas-lathe` starts from `G19`, `G107 Y0 C0 R{r}`, `G107`, `G18`, `Y`, a length; `fanuc-generic-lathe` from `G7.1 C{r}`, `G7.1 C0`, `C`, degrees. |
| `liveTap` | From the `liveTapAxial` and `liveTapRadial` options (`liveTapAxialLeft` and `liveTapRadialLeft` for a left-hand thread): blocks separated by `\|`, with `{rpm}`, `{lead}`, `{x}`, `{y}`, `{z}`, `{c}` and `{r}`. Empty on `fanuc-generic-lathe`, where a live tap is refused until they are set. `haas-lathe` starts from `S{rpm}`, `G18 G95 C{c} Z{z} R{r} F{lead}` and `G19 G195 X{x} F{lead}` (left hand: `G186` and `G196`). |
| `coolant` | the `coolantCodes` code of each coolant in `coolants` not yet on, in that order; `off` first when one that is on is left out (DL-0116) |
| `toolLength` | `G0 G43 H<n> Z..` (`tcpOnOffset` when tool centre point control starts) |
| `rapid` | `G0 X Y Z [A B C]` |
| `linear` | `[G93/G94] G1 X Y Z [A B C] F`; with a thread lead `G32 X Z F<lead>`. Lathe: with the spindle stopped (a bar pull), `G98` first and feeds per minute, then `G99` when it turns again |
| `arc` | `G2`/`G3 X Y [Z] I J F` (`I K` in G18, `J K` in G19, or `R`); a plane change writes `G17`/`G18`/`G19`; `G94` first after a `G93` move |
| `dwell` | `G4 P<ms>` or `G4 X<s>` |
| `stop` | A [G-code insert](nc-program.md#g-code-inserts)'s stop: its `message` as a comment, then `M01` (optional) or `M00`. The coolants that were on may be on or off after it (M01 with the switch off): the next `coolant` turns off any of them it does not want, and turns on those it wants; the NC program states the spindle and coolant again before the next cut |
| `raw` | A G-code insert's own G-code: each line a block, as typed, numbered as the post's blocks (`/` at the start: a block to skip). The engine calls `forgetModes()` after it, outside the code that the back-plot verification leaves out |
| `cycle` | first hole: `G99 G81..G86/G73/G89 X Y Z<bottom> R<retract> [Q<peck>] [P<ms>] F` (P for `dwell` and `bore_dwell`); `fine_bore` is `G76 .. Q<shift> [P<ms>]`, the shift's direction and the spindle's angle being the control's settings, so a post declares it only for a machine whose settings match the operation's (the generic posts do not: it arrives as moves with `spindle_orient`); `back_bore` is `G98 G87 X Y Z<top> R<bottom> Q<shift> [P<ms>] F`, on the same condition; next holes of the same cycle: `X Y`. `G94` first after a `G93` move. A tapping cycle's F (`tap`, `tap_left`, `tap_peck`, `tap_left_peck`, fed per minute) is the spindle speed as the S word writes it, in whole rpm, times the tap's pitch, with up to `tapFeedDecimals` digits after the point: the control takes F / S as the lead, so F differs from the tapping feed the operation shows (worked out from the unrounded speed) by up to half the pitch per minute. With S319 a 1.5 mm tap is `F478.5`; in inches a 20 TPI tap at S318 is `F15.9`, and a pitch with no exact decimal, such as 1.5 mm in inches, is rounded to `tapFeedDecimals` (`F18.7795`). The base declares no `cycleFeatures`: a peck or chip break with a peck reduction, a cumulative depth, a dwell or another chip break retract arrives as moves (a subclass that writes them declares them and extends `cycle`). Peck tapping (`tap_peck`, `tap_left_peck`) is `G84`/`G74` with `Q<peck>` on a mill, for a control whose peck tapping is on. A left-hand tap (`tap_left`) is `G74` on a mill. On a lathe a tap is a rapid to the R plane, then `G84 X Z<bottom> F` without an R word; a left-hand tap uses the `tapLeft` option's code, and is refused while that is empty (`haas-lathe` starts from `G184`) |
| `cycleCancel` | `G80` |
| `compensationOn` / `compensationOff` | `G41`/`G42` + `cutterCompOffset`, or `G40`, merged into the next move. Lathe: first a comment with the tool's nose radius and tip orientation, which the control's offset page has to hold |
| `index` | `G0 A.. C..` (all rotary axes) |
| `homeZ` | `homeZBlocks` |
| `tcpOff` | `tcpOffBlock` |
| `probe` | `G94` first after a `G93` move; the hooks of [Probing](#probing); refused for a cycle that sets a work offset unless `probeEnd` is overridden; a check by default `(PROBE <FEATURE>: CHECK WITHIN ..)`, every move as `G31 X Y Z F`, then `(PROBE RESULT NOT USED: ...)` and one warning |
| `programEnd` | `footer`; on `FanucLathe`, by the `partLoop` option: `end` (the footer), `repeat` (the footer up to its M30, then `M99`) or `count` (that, with `partCounter` counting up to `partCount` in a custom macro, `M99` until then, and `N9999` resetting it before `M30`) |
| `chuck` | Lathe: the main spindle's from the `chuckOpen` or `chuckClose` option, the sub-spindle's from `subChuckOpen` or `subChuckClose` (blocks separated by `\|`), empty on `fanuc-generic-lathe` and refused while empty; `haas-lathe` starts from `M11` and `M10` |
| `barFeeder` | Lathe: the `barFeederOn` or `barFeederOff` option, empty and refused while empty |
| `operationBegin` | Lathe: when the work changes spindle (the operation's `spindle`), the `subSpindleSelect` or `mainSpindleSelect` option first; empty and refused while empty |
| `subAxis` | Lathe: `G0` or `G98 G1` with the `z2Letter` option and Z2, `F` per minute; refused while the letter is empty |
| `spindleSync` | Lathe: the `syncOn`, `syncAngleOn` (with `{angle}`) or `syncOff` option; empty and refused while empty |
| `rapid`, `linear`, `arc`, `toolLength` on the sub-spindle | With the `subZ` option `mirror` (`fanuc-generic-lathe`'s start): Z and the arc centre's Z negated, arcs turned the other way, since the work's Z runs towards the main spindle; `as_is` for a control that mirrors it itself. Canned cycles there are refused while mirrored |

Words are written only when their value changes (X, Y, Z, A, B, C, F, the motion code).

On `FanucLathe` there is no Y word until a move takes the tool off the spindle's centre in Y as
the program writes it, so a rounding error in Y writes nothing. Such a move on a machine without
a Y axis stops the post with an error that names the machine.

## Helpers for subclasses

| Member | Does |
|---|---|
| `this.formats` | The number formats (`linear`, `feed`, `feedPerRev`, `dwell`, `rotary`, `inverseTime`, `lead`, `tapFeed`, `whole`), made in `programBegin` |
| `this.axisWords`, `this.rotaryWords` | The X/Y/Z and A/B/C words |
| `this.position` | Where the tool is, in mm (program coordinates) |
| `this.motion` | The motion code in effect (`"G0"`, `"G1"`, ...; `null` when unknown) |
| `this.pending` | Words waiting for the next block that moves (work offset, plane, G41/G42/G40) |
| `toUnit(mm)`, `length(mm)` | A length in the output unit; formatted |
| `expand(template, tool, toolName)` | Fills a template |
| `motionWord(g)` | `g` when it is not the motion in effect, else `""` |
| `axes(target, forceXY, words)` | Pushes the X/Y/Z words of a target onto `words` |
| `rotary(i, force, words)` | Pushes the A/B/C words of a move onto `words` |
| `feedMode(i)` | `"G93"` or `"G94"` when a linear move changes between inverse-time and per-minute feed, else `""` |
| `feedWord(feed)` | `"F.."` when the feed changes (per revolution when `feedPerRev` and the spindle turns) |
| `cycleFeedWord(c)` | The F word of canned cycle `c`: for a tapping cycle fed per minute, the written S times the pitch (see `cycle`); otherwise `feedWord(c.feed)` |
| `leaveInverseTime()` | Queues `G94` when the last linear move left the control in inverse time (`G93`); `arc`, `cycle` and `probe` call it first. A subclass that writes its own feed block outside `linear` calls it too |
| `takePending()`, `flushPending()` | Takes the pending words; writes them as a block |
| `selectPlane(plane)` | Queues `G17`/`G18`/`G19` when the plane changes |
| `workOffsetCode(n)` | The code of work offset `n` as the manifest declares it; an error for one it does not declare |
| `forgetModes()` | After code the post did not write (the engine calls it after `raw`, when the post has it): writes `safeStart` again and forgets the motion code, the axes, the feed, the cycle and the spindle speed, so each is written again. Any coolant may be on (`coolantsUnsure` is null): the next `coolant` writes the coolant off first. A subclass that keeps state of its own resets it here too; the lathe writes its polar and cylindrical interpolation off blocks (`polarOff`, `wrapOff`) first, and takes the feed mode from `safeStart` (`G99`), so the next move with the spindle stopped writes `G98` again |

## Overriding

Call `super` for what stays the same:

```js
toolChange(i) {
  out.block("G91 G28 Z0.");      // retract before the change
  out.block("G90");
  super.toolChange(i);
  // Preload the next tool (tools are listed in order of first use).
  const k = this.program.tools.findIndex((t) => t.number === i.tool);
  const next = this.program.tools[k + 1];
  if (next) out.block(`T${next.number}`);
}
```

Override `operationBegin` to write more about an operation (its tool, comment, options), and
`programBegin` / `programEnd` for headers and footers that need logic. `super.programBegin`
makes the formats and the state and writes the header and safe start. Write lines that must come
first before calling it, and the rest after.

## Probing

A probing cycle (DL-0090, [ADR-0008](https://github.com/just-push-it/OxCAM/blob/main/docs/adr/0008-probing-in-the-post-api.md)) is one `probe`
instruction ([NC program](nc-program.md#probing)). `FanucMill.probe` writes it through hooks:

| Hook | Called | Writes by default |
|---|---|---|
| `probeOn(cycle)` | before the first cycle after a tool change | nothing, and one warning per program |
| `probeBegin(cycle)` | each cycle | `(PROBE BORE: SET G55 XY)`, `(PROBE BOSS: CHECK WITHIN 0.05)` |
| `probePosition(move, cycle)` | each protected positioning move | `G31 X Y Z F<fast_feed>` |
| `probeMeasure(move, cycle)` | each measuring move | `G31 X Y Z F<measure_feed>` to `move.x/y/z`, past the surface by the overtravel |
| `probeEnd(cycle)` | each cycle | checks: `(PROBE RESULT NOT USED: ...)`, and one warning per program |
| `probeOff()` | before the next tool change, and at the program's end | nothing |

Plain G-code cannot use what the probe measured. A cycle that sets a work offset is therefore
refused unless the post overrides `probeEnd` (the base compares `this.probeEnd` with its own).
Otherwise the program would probe and then cut on the old offset. The error names the operation.

A feature check changes nothing the program uses. The generic output moves the probe and touches,
and says in the program and as a warning that the check is not made. After a cycle every axis,
the motion code and the feed are written again, because a skip move or a macro may stop anywhere.

The code that switches the probe on depends on the machine and the probe, so no post that comes
with OxCAM writes one. Posting a program that probes then warns that it has no code to switch the
probe on. Write yours in `probeOn` and the warning goes away. If your probe needs no code, write a
comment there (`out.comment("PROBE ALWAYS ON")`): anything `probeOn` writes counts.
A post that replaces `probe` itself calls `this.startProbing(cycle)` before its first probing move
to get `probeOn` and the warning.

A post for a machine with a probe overrides the hooks to call the probe's macro programs. Their
program numbers and argument letters are in the probe maker's manual. OxCAM ships none, and the
numbers below are made up:

```js
import { FanucMill } from "oxcam:fanuc";
import { out } from "oxcam:post";

export default class extends FanucMill {
  probeOn(cycle) { out.block("G65 P8000"); }            // the probe maker's "probe on"
  probeOff() { out.block("G65 P8001"); }
  probePosition(move, cycle) {                          // a protected move
    out.block(`G65 P8010 X${this.length(move.x)} Y${this.length(move.y)} Z${this.length(move.z)}`);
  }
  probeMeasure(move, cycle) {}                          // the cycle's macro below measures
  probeEnd(cycle) {                                     // measure, then set the offset
    if (cycle.feature === "bore") {
      out.block(`G65 P8020 D${this.length(cycle.size)} S${cycle.work_offset}`);
    }
  }
}
```

`cycle.work_offset` is 0 and `cycle.check` true for a feature check, with `cycle.tolerance`.
`this.workOffsetCode(n)` gives the code of work offset `n` as the manifest declares it.
